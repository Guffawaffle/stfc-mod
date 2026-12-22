"""Measure an Actions cache and request a fresh Zig build after an oversized fallback."""

import hashlib
import os
import re
import stat
import subprocess
from pathlib import Path


MIB = 1024 * 1024


def native_cpu():
    """Compare Zig's native inputs across runners without logging the environment."""
    try:
        targets = subprocess.check_output(["zig", "targets"], stderr=subprocess.DEVNULL, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    # Zig 0.16 prints ZON. Ignore unknown formats and the catalog of non-native CPUs.
    native = targets.partition(b".native = .{")[2]
    triple = re.search(rb'\.triple\s*=\s*"([A-Za-z0-9_.-]+)"', native)
    model = re.search(rb'\.name\s*=\s*"([A-Za-z0-9_.-]+)"', native)
    features = re.search(rb'\.features\s*=\s*\.\{([^}]*)\}', native)
    if not triple or not model or not features:
        return None
    names = sorted(re.findall(rb'"([^"]+)"', features[1]))
    digest = hashlib.sha256(b"\n".join(names)).hexdigest()[:12]
    return f"Zig native CPU: {model[1].decode('ascii')} ({triple[1].decode('ascii')}, features {digest})."


def measure(path):
    """Logical archive inputs, never follow directory links or Windows junctions."""
    pending = [path]
    size = files = 0
    while pending:
        directory = pending.pop()
        info = directory.lstat()
        if (not stat.S_ISDIR(info.st_mode)
                or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise OSError("unexpected cache directory")
        with os.scandir(directory) as entries:
            for entry in entries:
                info = entry.stat(follow_symlinks=False)
                if stat.S_ISDIR(info.st_mode):
                    pending.append(Path(entry.path))
                else:
                    files += 1
                    size += info.st_size
    return size, files


def restore_kind(env):
    if env.get("CACHE_EXACT") == "true":
        return "exact hit"
    if env.get("CACHE_MATCHED") == "true":
        return "fallback hit"
    if env.get("CACHE_REFRESH") == "true":
        return "no restore, refreshing oversized Zig cache"
    return "no restore"


def report(env):
    path = Path(env["CACHE_PATH"])
    label = "Profiles packages" if env.get("CACHE_PROFILES") == "true" else "Zig"
    limit = env.get("CACHE_LIMIT_MIB")
    try:
        size, files = measure(path)
    except OSError as exc:
        if (not limit and isinstance(exc, FileNotFoundError) and not path.exists()
                and env.get("CACHE_EXACT") != "true" and env.get("CACHE_MATCHED") != "true"):
            size, files = 0, 0
        else:
            return f"{label} cache size unavailable ({type(exc).__name__})." + (
                " Skipping cache save." if limit else ""), {}
    usage = f"{size / MIB:,.1f} MiB ({size:,} bytes) in {files:,} {'file' if files == 1 else 'files'}"
    if not limit:
        return f"{label} cache after restore ({restore_kind(env)}): {usage}.", {"bytes": size}

    before = env.get("CACHE_START_BYTES", "")
    change = f" ({(size - int(before)) / MIB:+,.1f} MiB)" if before.isdecimal() else ""
    eligible = 0 < size <= int(limit) * MIB
    outputs = {"within_limit": "true"} if eligible else {}
    if env.get("GITHUB_EVENT_NAME") == "pull_request":
        decision = "Pull request, restore only"
    elif env.get("CACHE_EXACT") == "true":
        decision = "Exact hit, no save needed"
    elif eligible:
        decision = "Eligible for save"
    elif not size:
        decision = "Empty, skipping save"
    elif (env.get("GITHUB_EVENT_NAME") == "push" and env.get("CACHE_PROFILES") != "true"
          and env.get("CACHE_EXACT") == "false"
          and before.isdecimal() and int(before) > 0):
        # actions/cache reports "false" on fallback and leaves cache-hit empty on a miss.
        # A cold build that's too large must not force every subsequent push cold.
        decision = "Over limit"
        outputs["refresh"] = "true"
    else:
        decision = "Over limit, keeping the previous archive"
    return f"{label} cache after build: {usage}{change}. Limit {int(limit):,} MiB. {decision}.", outputs


if __name__ == "__main__":
    message, outputs = report(os.environ)
    if (os.environ.get("RUNNER_OS") in ("Windows", "Linux") and not os.environ.get("CACHE_LIMIT_MIB")
            and os.environ.get("CACHE_PROFILES") != "true" and (cpu := native_cpu())):
        message += " " + cpu
    if outputs.get("refresh"):
        try:
            with Path(".zig-cache-refresh").open("x", encoding="ascii") as marker:
                marker.write("refresh\n")
        except OSError:
            message += " Unable to create the Zig refresh marker. Keeping the previous archive."
            del outputs["refresh"]
        else:
            message += " Requesting a fresh Zig cache on the next push."
    print(message)
    if outputs:
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
            for key, value in outputs.items():
                print(f"{key}={value}", file=output)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        try:
            with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
                print(message, file=summary)
        except OSError:
            pass  # The log already has the measurement.
