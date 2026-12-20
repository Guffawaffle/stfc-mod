#!/usr/bin/env python3
"""Retry transient Zig dependency fetches, with an optional bounded fetch before the build."""

import os
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time


TRANSIENT_FETCH = re.compile(
    rb"(?:[^\r\n]*[/\\])?build\.zig\.zon:\d+:\d+: error: (?:bad HTTP response code: "
    rb"'(?:408|429|500|502|503|504)(?: [^'\r\n]*)?'|invalid HTTP response: HttpConnectionClosing)"
)
OTHER_FAILURE = re.compile(rb"\berror:|\bfail(?:ed|ure)?\b", re.IGNORECASE)
RETRY_DELAYS = (10, 20)
FETCH_TIMEOUT = 120
TIMEOUT_STATUS = 124
PROGRESS_INTERVAL = 60
BUILD_TOOLS = {"zig", "build", "clang", "clang++", "ld", "libtool", "swiftc", "swift-frontend", "actool", "xcrun"}


def note(notes, message):
    # Progress logging must never override a build exit code or a signal.
    try:
        print(f"ci-build-retry: {message}", file=notes, flush=True)
        return True
    except (OSError, ValueError):
        return False


class Diagnostics:
    def __init__(self):
        self.pending = b""
        self.transient = False
        self.other_failure = False

    def line(self, line):
        if TRANSIENT_FETCH.fullmatch(line.rstrip(b"\r")):
            self.transient = True
        elif OTHER_FAILURE.search(line):
            self.other_failure = True

    def feed(self, chunk):
        lines = (self.pending + chunk).split(b"\n")
        self.pending = lines.pop()
        for line in lines:
            self.line(line)
        # Do not retain unbounded output or guess at an incomplete diagnostic.
        if len(self.pending) > 65536:
            self.other_failure = True
            self.pending = b""

    def retryable(self, *, timed_out=False):
        self.line(self.pending)
        return (self.transient or timed_out) and not self.other_failure


def relay(stream, output, diagnostics=None):
    while chunk := stream.read(65536):
        output.write(chunk)
        output.flush()
        if diagnostics is not None:
            diagnostics.feed(chunk)


class CompileSummary:
    """Read only explicit compile results from the final Zig --summary all tree."""
    def __init__(self):
        self.tail = bytearray()

    def feed(self, chunk):
        self.tail.extend(chunk)
        # The summary comes last. Ignore an unrecognized or truncated summary.
        del self.tail[:-512 * 1024]

    def describe(self):
        clean = re.sub(rb"\x1b\[[0-9;]*m", b"", self.tail)
        _, marker, tree = clean.rpartition(b"Build Summary: ")
        if not marker or not re.match(rb"\d+/\d+ steps succeeded", tree):
            return ""
        counts = {"target": [], "host": []}
        mods = ""
        # Zig can draw the tree with terminal line graphics. Default test steps omit the name.
        tree = re.sub(rb"\x1b\(0(?:[mt]q|x)\x1b\(B", b"|", tree)
        # Repeated graph references such as "(reused)" do not represent extra cache hits.
        for name, target, result, elapsed in re.findall(
            rb"^[ |+\-\t]*compile[ \t]+(?:lib|exe|obj|test)(?:[ \t]+(\S+))?[ \t]+\S+[ \t]+(\S+)"
            rb"[ \t]+(cached|success)\b(?:[ \t]+(\d+(?:[num]s|s|m))\b)?",
            tree, flags=re.MULTILINE,
        ):
            group = "host" if target == b"native" else "target"
            counts[group].append(result == b"cached")
            if name == b"mods":
                mods = "mods " + ("cached" if result == b"cached" else "compiled")
                if elapsed:
                    mods += f" in {elapsed.decode('ascii')}"
        # Linux builds native fixtures as well as host tools without a separate target.
        if not counts["target"]:
            counts["native"] = counts.pop("host")
        parts = [f"{sum(hits)}/{len(hits)} {group} compile steps cached" for group, hits in counts.items() if hits]
        if mods:
            parts.append(mods)
        return ", ".join(parts)


def cpu_seconds(clock):
    # BSD ps shows fractional seconds, Linux ps can prefix a day count.
    match = re.fullmatch(r"(?:(\d+)-)?(?:(\d+):)?(\d+):(\d+(?:\.\d+)?)", clock)
    if not match:
        return None
    days, hours, minutes, seconds = match.groups("0")
    return ((int(days) * 24 + int(hours)) * 60 + int(minutes)) * 60 + float(seconds)


def summarize_tools(snapshot, root, previous):
    """Summarize only the running build tree. Never print paths, arguments or unknown names."""
    children, processes = {}, {}
    for row in snapshot.splitlines():
        fields = row.split(None, 4)
        if len(fields) != 5:
            continue
        pid, parent, cpu, clock, name = fields
        if not (pid.isdecimal() and parent.isdecimal() and re.fullmatch(r"\d+(?:\.\d+)?", cpu)):
            continue
        children.setdefault(int(parent), []).append(int(pid))
        # Darwin's ucomm is space-padded, even in the last column.
        processes[int(pid)] = (os.path.basename(name.rstrip()), float(cpu), cpu_seconds(clock))
    if root not in processes:
        return ""
    pending, counts, total = [root], {}, 0.0
    current, advanced = {}, 0.0
    while pending:
        pid = pending.pop()
        if pid not in processes:
            continue
        name, cpu, seconds = processes.pop(pid)
        # All sampled descendants were started by this invocation. Short-lived
        # children that exit between snapshots are not included in this delta.
        if seconds is not None:
            current[pid] = seconds
            advanced += max(0.0, seconds - previous.get(pid, 0.0))
        if name not in BUILD_TOOLS:
            name = "other"
        counts[name] = counts.get(name, 0) + 1
        total += cpu
        pending.extend(children.get(pid, ()))
    tools = ", ".join(f"{name} x{count}" for name, count in sorted(counts.items()))
    previous.clear()
    previous.update(current)
    delta = f" | live processes +{advanced:.1f} CPU seconds" if current else ""
    return f" | {tools} | combined CPU {total:.1f}%{delta}"


def tool_activity(pid, previous):
    if os.name != "posix":
        return ""
    try:
        # Request executable names only. One bounded sample per minute.
        name = "ucomm" if sys.platform == "darwin" else "comm"
        snapshot = subprocess.check_output(
            ["/bin/ps", "-A", "-o", "pid=", "-o", "ppid=", "-o", "pcpu=", "-o", "time=", "-o", name + "="],
            stderr=subprocess.DEVNULL,
            env={**os.environ, "LC_ALL": "C"}, timeout=3, text=True, errors="replace",
        )
        return summarize_tools(snapshot, pid, previous)
    except (OSError, subprocess.SubprocessError, ValueError):
        return ""


def output_entries():
    # Count only the top level of Zig's output cache, never walk the cache tree here.
    cache = os.environ.get("ZIG_LOCAL_CACHE_DIR")
    if not cache:
        return None
    try:
        with os.scandir(os.path.join(cache, "o")) as entries:
            return sum(1 for _ in entries)
    except FileNotFoundError:
        return 0
    except OSError:
        return None


def report_progress(child, done, notes, phase, start):
    # The main thread still owns the child's output, exit status and cancellation.
    clocks, entries = {}, output_entries()
    while not done.wait(PROGRESS_INTERVAL):
        if child.poll() is not None:
            return
        activity = tool_activity(child.pid, clocks)
        now = output_entries()
        if now is not None and entries is not None:
            activity += f" | output cache entries {now:,} ({now - entries:+,})"
        entries = now
        if done.is_set() or child.poll() is not None:
            return
        if not note(notes, f"{phase} running for {time.monotonic() - start:.0f}s{activity}"):
            return


def stream_attempt(command, popen, output, diagnostics=None, *, progress=None):
    with popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0) as child:
        done = threading.Event()
        reporter = None
        try:
            if progress:
                reporter = threading.Thread(target=report_progress, args=(child, done, *progress), daemon=True)
                try:
                    reporter.start()
                except (OSError, RuntimeError):
                    reporter = None
            relay(child.stdout, output, diagnostics)
            return child.wait()
        except BaseException:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
            raise
        finally:
            done.set()
            if reporter and reporter.is_alive():
                reporter.join(timeout=4)


def stop_fetch(child):
    # Zig can spawn a build runner. Reap the attempt before another one touches the same cache.
    status = child.poll()
    if status is not None:
        return status
    if os.name == "nt":
        taskkill = os.path.join(os.environ["SystemRoot"], "System32", "taskkill.exe")
        try:
            subprocess.run([taskkill, "/PID", str(child.pid), "/T", "/F"], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=10)
        except (OSError, subprocess.SubprocessError):
            status = child.poll()
            if status is not None:
                return status
            child.kill()
            child.wait(timeout=5)
            raise
    else:
        try:
            os.killpg(child.pid, signal.SIGKILL)
        except ProcessLookupError:
            return child.wait(timeout=10)
    child.wait(timeout=10)
    return None


def wait_for_fetch(child, timeout, notes):
    deadline = time.monotonic() + timeout
    next_report = PROGRESS_INTERVAL
    # Short waits let Python handle cancellation promptly on Windows.
    while (remaining := deadline - time.monotonic()) > 0:
        if timeout - remaining >= next_report:
            note(notes, f"still fetching Zig dependencies "
                        f"({timeout - remaining:.0f}s of {timeout:g}s allowed this attempt).")
            next_report += PROGRESS_INTERVAL
        try:
            return child.wait(timeout=min(remaining, 0.25))
        except subprocess.TimeoutExpired:
            pass
    status = child.poll()
    if status is not None:
        return status
    raise subprocess.TimeoutExpired(child.args, timeout)


def fetch_attempt(command, popen, output, diagnostics, timeout, notes=None):
    # A descendant holding an output pipe open cannot extend the attempt deadline.
    # Keep the fetch diagnostics on disk and replay them as soon as the attempt finishes.
    with tempfile.TemporaryFile() as capture:
        group = (
            {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP}
            if os.name == "nt" else {"start_new_session": True}
        )
        child = popen(command, stdout=capture, stderr=subprocess.STDOUT, **group)
        timed_out = False
        try:
            status = wait_for_fetch(child, timeout, notes)
        except subprocess.TimeoutExpired:
            status = stop_fetch(child)
            if status is None:
                status, timed_out = TIMEOUT_STATUS, True
        except BaseException:
            if child.poll() is None:
                stop_fetch(child)
            raise
        finally:
            capture.seek(0)
            relay(capture, output, diagnostics)
        return status, timed_out


def run(command, *, timeout=None, popen=subprocess.Popen, sleep=time.sleep, output=None, notes=None):
    output = sys.stdout.buffer if output is None else output
    notes = sys.stderr if notes is None else notes
    for attempt in range(len(RETRY_DELAYS) + 1):
        diagnostics = Diagnostics()
        if timeout is None:
            status, timed_out = stream_attempt(command, popen, output, diagnostics), False
        else:
            status, timed_out = fetch_attempt(command, popen, output, diagnostics, timeout, notes)
        if timed_out:
            note(notes, f"Zig dependency fetch timed out after {timeout:g}s.")
        # Negative statuses are POSIX signals; 128+ includes shell cancellation
        # statuses and Windows exception statuses such as CTRL_C_EXIT.
        if not 0 < status < 128 or not diagnostics.retryable(timed_out=timed_out) or attempt == len(RETRY_DELAYS):
            return status
        delay = RETRY_DELAYS[attempt]
        reason = "Zig dependency fetch timeout" if timed_out else "transient Zig dependency HTTP failure"
        note(notes, f"{reason}; retrying attempt {attempt + 2}/{len(RETRY_DELAYS) + 1} in {delay}s.")
        sleep(delay)


def run_with_prefetch(command, *, timeout=FETCH_TIMEOUT, popen=subprocess.Popen, sleep=time.sleep, output=None,
                      notes=None):
    if len(command) < 2 or command[1] != "build":
        raise ValueError("--prefetch expects a zig build command")
    output = sys.stdout.buffer if output is None else output
    notes = sys.stderr if notes is None else notes
    start = time.monotonic()
    note(notes, f"fetching Zig dependencies ({timeout:g}s per attempt).")
    fetch = [*command[:2], "--fetch=needed", *command[2:]]
    status = run(fetch, timeout=timeout, popen=popen, sleep=sleep, output=output, notes=notes)
    ready = time.monotonic()
    if status:
        note(notes, f"fetch failed after {ready - start:.1f}s (exit {status}).")
        return status
    phase = "Zig tests" if len(command) > 2 and command[2].startswith("test-") else "Zig build"
    note(notes, f"dependencies ready in {ready - start:.1f}s. Starting {phase}.")
    summary = CompileSummary() if ("--summary", "all") in zip(command, command[1:]) else None
    status = stream_attempt(command, popen, output, diagnostics=summary, progress=(notes, phase, ready))
    note(notes, f"{phase} finished in {time.monotonic() - ready:.1f}s (exit {status}).")
    if status == 0 and summary and (report := summary.describe()):
        note(notes, report)
        if os.environ.get("GITHUB_STEP_SUMMARY"):
            try:
                with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as output_file:
                    print(f"**{phase}** — {report}.", file=output_file)
            except OSError:
                pass
    return status


def main():
    command = sys.argv[1:]
    prefetch = command[:1] == ["--prefetch"]
    if prefetch:
        command = command[1:]
    if command[:1] == ["--"]:
        command = command[1:]
    if not command:
        print("usage: ci-build-retry.py [--prefetch] [--] command [args ...]", file=sys.stderr)
        return 2

    def terminate(signum, frame):
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGTERM, terminate)
    try:
        return run_with_prefetch(command) if prefetch else run(command)
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        print(f"ci-build-retry: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    result = main()
    if result < 0 and os.name != "nt":
        # Preserve child signal termination for the caller, not a wrapped code.
        if -result not in (signal.SIGKILL, signal.SIGSTOP):
            signal.signal(-result, signal.SIG_DFL)
        os.kill(os.getpid(), -result)
    if os.name == "nt" and result > 0x7FFFFFFF:
        result -= 0x100000000
    sys.exit(result)
