"""Local CI retry fixtures; no network, compiler, game or external dependencies."""

import io
import os
from pathlib import Path
import runpy
import signal
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "scripts/ci-build-retry.py"
API = runpy.run_path(str(SCRIPT))
FETCH = b"D:\\a\\stfc-mod\\stfc-mod\\build.zig.zon:86:20: error: bad HTTP response code: '504 Gateway Timeout'\r\n"
CLOSING = b"build.zig.zon:86:20: error: invalid HTTP response: HttpConnectionClosing\n"


class FixtureProcess:
    def __init__(self, output, status, stdout=subprocess.PIPE):
        class ShortReads(io.BytesIO):
            def read(self, size):
                return super().read(min(size, 13))

        self.stdout = None
        if stdout == subprocess.PIPE:
            self.stdout = ShortReads(output)
        else:
            stdout.write(output)
            stdout.flush()
        self.status = status

    def __enter__(self):
        return self

    def __exit__(self, *args):
        if self.stdout is not None:
            self.stdout.close()

    def wait(self, timeout=None):
        return self.status

    def poll(self):
        return self.status


class BuildRetryTests(unittest.TestCase):
    def invoke(self, attempts, *, sleep=None):
        calls, delays = [], []
        output, notes = io.BytesIO(), io.StringIO()
        fixtures = iter(attempts)

        def popen(command, **kwargs):
            calls.append(list(command))
            return FixtureProcess(*next(fixtures))

        status = API["run"](
            ["zig", "build", "test-mod", "-Dtarget=x86_64-windows-msvc"],
            popen=popen, sleep=delays.append if sleep is None else sleep, output=output, notes=notes,
        )
        return status, calls, delays, output.getvalue(), notes.getvalue()

    def test_transient_fetch_then_success_keeps_command_and_output(self):
        result = self.invoke([(FETCH, 1), (b"tests passed\n", 0)])
        status, calls, delays, output, notes = result
        self.assertEqual(status, 0)
        self.assertEqual(len(calls), 2)
        self.assertEqual(calls[0], calls[1])
        self.assertEqual(delays, [10])
        self.assertEqual(output, FETCH + b"tests passed\n")
        self.assertIn("attempt 2/3 in 10s", notes)

    def test_closed_dependency_connection_is_retryable_but_compiler_errors_are_not(self):
        closed = (b"/Users/runner/work/stfc-mod/mod/build.zig.zon:71:20: error: "
                  b"invalid HTTP response: HttpConnectionClosing\n")
        status, calls, delays, _, _ = self.invoke([(closed, 1), (b"tests passed\n", 0)])
        self.assertEqual((status, len(calls), delays), (0, 2, [10]))
        status, calls, delays, _, _ = self.invoke([(closed + b"native.cc:4: error: invalid type\n", 1)])
        self.assertEqual((status, len(calls), delays), (1, 1, []))
        for failure in (
            CLOSING.replace(b"build.zig.zon", b"source.cc"),
            CLOSING.replace(b"HttpConnectionClosing", b"HttpHeadersInvalid"),
            CLOSING.replace(b"Closing", b"Closing (unexpected suffix)"),
        ):
            with self.subTest(failure=failure):
                status, calls, delays, _, _ = self.invoke([(failure, 1)])
                self.assertEqual((status, len(calls), delays), (1, 1, []))

    def test_transient_fetch_exhaustion_preserves_last_failure(self):
        status, calls, delays, output, notes = self.invoke([(FETCH, 1), (FETCH, 2), (FETCH, 7)])
        self.assertEqual(status, 7)
        self.assertEqual(len(calls), 3)
        self.assertEqual(delays, [10, 20])
        self.assertEqual(output, FETCH * 3)
        self.assertEqual(notes.count("retrying"), 2)

    def test_supported_transient_statuses_and_manifest_paths(self):
        for code in (408, 429, 500, 502, 503, 504):
            for path in (b"build.zig.zon", b"/Users/runner/work/stfc-mod/stfc-mod/build.zig.zon"):
                with self.subTest(code=code, path=path):
                    failure = path + b":71:20: error: bad HTTP response code: '" + str(code).encode() + b" HTTP reason'"
                    status, calls, *_ = self.invoke([(failure, 1), (b"", 0)])
                    self.assertEqual((status, len(calls)), (0, 2))

    def test_real_failures_and_mixed_diagnostics_do_not_retry(self):
        failures = (
            FETCH.replace(b"504 Gateway Timeout", b"404 Not Found"),
            b"src/mod/config.cc:35:2: error: use of undeclared identifier 'foo'\n",
            b"error: 'sync.test upload' failed: TestUnexpectedResult\n",
            b"1/2 sync.test upload...FAIL (TestUnexpectedResult)\n",
            FETCH.replace(b"build.zig.zon", b"source.cc"),
        )
        for failure in failures:
            for output in (failure, FETCH + failure):
                with self.subTest(output=output):
                    status, calls, delays, actual, notes = self.invoke([(output, 1)])
                    self.assertEqual((status, len(calls), delays), (1, 1, []))
                    self.assertEqual(actual, output)
                    self.assertEqual(notes, "")

    def test_compile_failure_after_fetch_retry_stops_immediately(self):
        compiler = b"src/mod/config.cc:35:2: error: use of undeclared identifier 'foo'\n"
        status, calls, delays, output, _ = self.invoke([(FETCH, 1), (compiler, 5)])
        self.assertEqual((status, len(calls), delays), (5, 2, [10]))
        self.assertEqual(output, FETCH + compiler)

    def test_cancellation_statuses_do_not_retry(self):
        for code in (-signal.SIGINT, -signal.SIGTERM, 130, 143, -1073741510, 0xC000013A):
            with self.subTest(code=code):
                status, calls, delays, *_ = self.invoke([(FETCH, code)])
                self.assertEqual((status, len(calls), delays), (code, 1, []))

    def test_cancellation_during_delay_does_not_launch_another_attempt(self):
        def cancel(delay):
            raise KeyboardInterrupt

        with self.assertRaises(KeyboardInterrupt):
            self.invoke([(FETCH, 1)], sleep=cancel)

    def test_streams_partial_binary_stdout_and_stderr_before_child_exits(self):
        process = None

        def popen(command, **kwargs):
            nonlocal process
            process = subprocess.Popen(command, stdin=subprocess.PIPE, **kwargs)
            return process

        class StreamingOutput(io.BytesIO):
            sent = False

            def flush(self):
                if not self.sent:
                    process.stdin.write(b"received\n")
                    process.stdin.flush()
                    self.sent = True

        output = StreamingOutput()
        child = (
            "import os, sys, threading; "
            "timeout = threading.Timer(5, lambda: os._exit(99)); timeout.start(); "
            "os.write(1, b'partial stdout \\xff'); os.write(2, b' and stderr \\xfe'); "
            "sys.stdin.buffer.readline(); timeout.cancel(); sys.exit(17)"
        )
        status = API["run"]([sys.executable, "-c", child], popen=popen, output=output, notes=io.StringIO())
        self.assertEqual(status, 17)
        self.assertEqual(output.getvalue(), b"partial stdout \xff and stderr \xfe")

    def test_cli_preserves_failure_status_and_literal_arguments(self):
        argument = "literal spaces; $variable $(command)"
        result = subprocess.run(
            [sys.executable, str(SCRIPT), "--", sys.executable, "-c",
             "import sys; print(sys.argv[1]); sys.exit(23)", argument],
            capture_output=True,
        )
        self.assertEqual(result.returncode, 23)
        self.assertEqual(result.stdout.decode().strip(), argument)
        self.assertEqual(result.stderr, b"")

    @unittest.skipIf(os.name == "nt", "POSIX signal return codes")
    def test_cli_preserves_child_signal_termination(self):
        for signum in (signal.SIGTERM, signal.SIGKILL):
            with self.subTest(signum=signum):
                result = subprocess.run(
                    [sys.executable, str(SCRIPT), sys.executable, "-c", f"import os; os.kill(os.getpid(), {signum})"],
                    capture_output=True,
                )
                self.assertEqual(result.returncode, -signum)

    @unittest.skipUnless(os.name == "nt", "Windows exception return codes")
    def test_cli_preserves_windows_ctrl_c_status(self):
        result = subprocess.run(
            [sys.executable, str(SCRIPT), sys.executable, "-c", "import os; os._exit(-1073741510)"],
            capture_output=True,
        )
        self.assertEqual(result.returncode, 0xC000013A)


class ProgressTests(unittest.TestCase):
    def test_summary_reaches_actions_without_copying_arbitrary_output(self):
        tree = (b"Build Summary: 2/2 steps succeeded\n+- compile test Debug native cached 33ms\n"
                b"+- compile exe private-name Debug native success 2s\n")
        attempts = iter([(b"", 0), (tree, 0)])
        output, notes = io.BytesIO(), io.StringIO()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary"
            with patch.dict(os.environ, GITHUB_STEP_SUMMARY=str(path)):
                status = API["run_with_prefetch"](
                    ["zig", "build", "test-mod", "--summary", "all"],
                    popen=lambda command, **kw: FixtureProcess(*next(attempts), stdout=kw["stdout"]),
                    output=output, notes=notes,
                )
            self.assertEqual((status, output.getvalue()), (0, tree))
            self.assertEqual(path.read_text(encoding="utf-8"), "**Zig tests** — 1/2 native compile steps cached.\n")
            self.assertIn("1/2 native compile steps cached", notes.getvalue())

    def test_compile_summary_handles_default_test_names_and_terminal_tree(self):
        summary = API["CompileSummary"]()
        summary.feed(b"Build Summary: 4/4 steps succeeded\n"
                     b"\x1b(0x\x1b(B  \x1b(0tq\x1b(B compile test Debug native success 2s\n"
                     b"\x1b(0mq\x1b(B compile test debug native cached 33ms\n"
                     b"+- compile test named Debug x86_64-macos.14.6 success 2s\n"
                     b"+- compile exe tool Debug native cached 3ms\n")
        self.assertEqual(summary.describe(), "0/1 target compile steps cached, 2/3 host compile steps cached")

    def test_compile_summary_counts_steps_not_graph_edges(self):
        summary = API["CompileSummary"]()
        data = (b"compile lib early fast native cached\nBuild Summary: 21/21 steps succeeded\r\n"
                b"|  +- compile lib mods ReleaseFast x86_64-macos.14.6 success 15m MaxRSS:1G\r\n"
                b"|  +- compile lib mods ReleaseFast x86_64-macos.14.6 (+19 more reused dependencies)\n"
                b"|     +- compile exe tools Debug native cached 4ms\n"
                b"+- compile lib spud fast x86_64-macos.14.6 (reused)\n"
                b"+- compile lib spud fast x86_64-macos.14.6 \x1b[32mcached\x1b[0m 20ms\n")
        for offset in range(0, len(data), 7):
            summary.feed(data[offset:offset + 7])
        self.assertEqual(summary.describe(), "1/2 target compile steps cached, 1/1 host compile steps cached, "
                                             "mods compiled in 15m")
        summary.feed(b"x" * (600 * 1024))
        self.assertEqual(summary.describe(), "")
        summary.feed(b"Build Summary: 1/1 steps succeeded\n+- compile lib mods fast aarch64-macos cached 15ms\n")
        self.assertEqual(summary.describe(), "1/1 target compile steps cached, mods cached in 15ms")

    def test_summary_only_counts_this_build_tree_and_omits_private_names(self):
        snapshot = """8 7 85.5 0:53.20 /toolchain/clang
                      6 1 1.5 00:00:01 zig
                      9 1 45.0 00:10:00 swiftc
                      7 6 20.0 00:00:20 build
                      10 7 6.0 0:04.80 /Users/runner/private name
                      11 6 12.0 00:00:08 clang
                      malformed line"""
        summarize = API["summarize_tools"]
        clocks = {}
        self.assertEqual(summarize(snapshot, 6, clocks),
                         " | build x1, clang x2, other x1, zig x1 | combined CPU 125.0% | live processes +87.0 CPU seconds")
        self.assertIn("+0.0 CPU seconds", summarize(snapshot, 6, clocks))
        self.assertIn("+65.0 CPU seconds", summarize(snapshot.replace("0:53.20", "1:58.20"), 6, clocks))
        self.assertEqual(summarize(snapshot, 70, clocks), "")
        self.assertEqual(API["cpu_seconds"]("1-01:02:03"), 90123)
        self.assertIsNone(API["cpu_seconds"]("?"))

    def test_darwin_padded_process_names(self):
        snapshot = "1 0 0.0 0:00.00 zig     \n2 1 0.0 0:00.00 build   \n3 2 92.1 0:03.00 zig     \n"
        self.assertIn("build x1, zig x2", API["summarize_tools"](snapshot, 1, {}))

    def test_cache_heartbeat_counts_top_level_entries_only(self):
        count = API["output_entries"]
        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ, ZIG_LOCAL_CACHE_DIR=directory):
            self.assertEqual(count(), 0)
            target = Path(directory) / "o" / "first"
            target.mkdir(parents=True)
            (target / "private-file").touch()
            (target.parent / "second").mkdir()
            self.assertEqual(count(), 2)
            with patch.object(os, "scandir", side_effect=PermissionError):
                self.assertIsNone(count())
        with patch.dict(os.environ, ZIG_LOCAL_CACHE_DIR=""):
            self.assertIsNone(count())

    def test_slow_fetch_announces_wait_without_extending_deadline(self):
        class Fetch(FixtureProcess):
            def wait(self, timeout):
                if not hasattr(self, "waited"):
                    self.waited = True
                    raise subprocess.TimeoutExpired("zig", timeout)
                return self.status

        notes = io.StringIO()
        with patch.object(API["time"], "monotonic", side_effect=[100, 100, 160]):
            self.assertEqual(API["wait_for_fetch"](Fetch(b"", 0), 120, notes), 0)
        self.assertIn("still fetching Zig dependencies (60s of 120s", notes.getvalue())

    def test_prefetch_failure_reports_exit_without_starting_build(self):
        notes = io.StringIO()
        status = API["run_with_prefetch"](
            ["zig", "build", "install"],
            popen=lambda command, **kw: FixtureProcess(b"error: invalid target", 2, stdout=kw["stdout"]),
            output=io.BytesIO(), notes=notes,
        )
        self.assertEqual(status, 2)
        self.assertIn("fetch failed after", notes.getvalue())
        self.assertNotIn("Starting", notes.getvalue())

    def test_quiet_build_reports_live_progress_without_changing_its_result(self):
        child = None

        def popen(command, **kwargs):
            nonlocal child
            if "--fetch=needed" in command:
                return FixtureProcess(b"ready\n", 0, stdout=kwargs["stdout"])
            script = ("import os, sys, threading; "
                      "threading.Timer(5, lambda: os._exit(99)).start(); "
                      "sys.stdin.buffer.readline(); os.write(1, b'output\\xff'); os._exit(7)")
            child = subprocess.Popen([sys.executable, "-c", script], stdin=subprocess.PIPE, **kwargs)
            return child

        class Notes(io.StringIO):
            def flush(self):
                if child and "running for" in self.getvalue() and not child.stdin.closed:
                    child.stdin.close()

        output, notes = io.BytesIO(), Notes()
        run = API["run_with_prefetch"]
        with patch.dict(run.__globals__, PROGRESS_INTERVAL=0.05), \
                patch.object(subprocess, "check_output", side_effect=subprocess.TimeoutExpired("ps", 3)):
            status = run(["zig", "build", "install", "--", "private-argument"],
                         popen=popen, output=output, notes=notes)
        self.assertEqual((status, output.getvalue()), (7, b"ready\noutput\xff"))
        messages = notes.getvalue()
        self.assertIn("dependencies ready in", messages)
        self.assertIn("Starting Zig build.", messages)
        self.assertIn("Zig build running for", messages)
        self.assertIn("Zig build finished in", messages)
        self.assertTrue(messages.rstrip().endswith("(exit 7)."))
        self.assertNotIn("private-argument", messages)

    def test_missing_reporter_and_closed_notes_do_not_mask_exit_or_signal(self):
        for code in (7, -signal.SIGTERM):
            output, notes = io.BytesIO(), io.StringIO()
            notes.close()
            attempts = iter([(b"ready\n", 0), (b"compiler output", code)])
            with self.subTest(code=code), patch("threading.Thread.start", side_effect=RuntimeError("no threads")):
                status = API["run_with_prefetch"](
                    ["zig", "build", "test-mod"],
                    popen=lambda command, **kw: FixtureProcess(*next(attempts), stdout=kw["stdout"]),
                    output=output, notes=notes,
                )
                self.assertEqual((status, output.getvalue()), (code, b"ready\ncompiler output"))


class PrefetchTests(unittest.TestCase):
    command = ["zig", "build", "test-mod", "-Dtarget=x86_64-windows-msvc", "-Dprofiles=true",
               "--", "literal test argument"]
    fetch = [*command[:2], "--fetch=needed", *command[2:]]

    def invoke(self, attempts):
        calls, delays = [], []
        output, notes = io.BytesIO(), io.StringIO()
        fixtures = iter(attempts)

        def popen(command, **kwargs):
            calls.append(list(command))
            return FixtureProcess(*next(fixtures), stdout=kwargs["stdout"])

        status = API["run_with_prefetch"](
            self.command, popen=popen, sleep=delays.append, output=output, notes=notes,
        )
        return status, calls, delays, output.getvalue()

    def test_prefetch_retries_with_same_options_and_build_runs_once(self):
        ready = b"dependencies ready\n"
        status, calls, delays, output = self.invoke([(CLOSING, 1), (ready, 0), (FETCH, 5)])
        self.assertEqual(status, 5)
        self.assertEqual(calls, [self.fetch, self.fetch, self.command])
        self.assertEqual(delays, [10])
        self.assertEqual(output, CLOSING + ready + FETCH)

    def test_failed_prefetch_never_starts_the_build(self):
        not_found = FETCH.replace(b"504 Gateway Timeout", b"404 Not Found")
        for attempts, expected, delays in (
            ([(not_found, 8)], 8, []),
            ([(FETCH, 1), (CLOSING, 2), (FETCH, 7)], 7, [10, 20]),
        ):
            with self.subTest(attempts=attempts):
                status, calls, actual_delays, output = self.invoke(attempts)
                self.assertEqual(status, expected)
                self.assertEqual(calls, [self.fetch] * len(attempts))
                self.assertEqual(actual_delays, delays)
                self.assertEqual(output, b"".join(chunk for chunk, _ in attempts))

    def test_prefetch_deadline_retries_and_reaps_hung_children(self):
        children, delays = [], []

        def popen(command, **kwargs):
            self.assertEqual(list(command), self.fetch)
            child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"], **kwargs)
            children.append(child)
            return child

        status = API["run_with_prefetch"](
            self.command, timeout=0.2, popen=popen, sleep=delays.append,
            output=io.BytesIO(), notes=io.StringIO(),
        )
        self.assertEqual(status, 124)
        self.assertEqual(delays, [10, 20])
        self.assertEqual(len(children), 3)
        self.assertTrue(all(child.poll() is not None for child in children))

    def test_prefetch_preserves_a_child_status_observed_during_timeout_cleanup(self):
        class JustExited(FixtureProcess):
            args = self.fetch

            def poll(self):
                if self.status is not None:
                    return super().poll()
                self.status = 23
                return None

        def popen(command, *, stdout, **kwargs):
            return JustExited(b"", None, stdout=stdout)

        status, timed_out = API["fetch_attempt"](self.fetch, popen, io.BytesIO(), API["Diagnostics"](), 0)
        self.assertEqual((status, timed_out), (23, False))


if __name__ == "__main__":
    unittest.main()
