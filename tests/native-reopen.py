"""Exercise the macOS updater's real quit and Launch Services handoff in a disposable app."""

import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time
import uuid


def compile_probe(root):
    source = Path("src/launcher/macos")
    delegate, separator, _ = (source / "LauncherMain.swift").read_text(encoding="utf-8").partition("\n@main\n")
    if not separator or "class AppDelegate:" not in delegate:
        raise RuntimeError("Could not isolate the launcher's AppDelegate")
    (root / "AppDelegate.swift").write_text(delegate, encoding="utf-8")
    # Only a same-file extension can prepare the controller's private post-install state.
    probe = Path(__file__).with_suffix(".swift").read_bytes()
    (root / "ModUpdate.swift").write_bytes((source / "ModUpdate.swift").read_bytes() + b"\n" + probe)
    binary = root / "ReopenProbe"
    subprocess.run([
        "xcrun", "swiftc", "-parse-as-library", "-D", "STFC_UPDATE_CHANNEL_SELECTION",
        "-target", os.uname().machine + "-apple-macosx14.6", source / "LauncherBuildIdentity.swift",
        root / "ModUpdate.swift", root / "AppDelegate.swift", "-o", binary,
    ], check=True, timeout=150)
    return binary


def make_app(binary, name, version):
    app = binary.parent / name
    executable = app / "Contents/MacOS" / binary.name
    executable.parent.mkdir(parents=True)
    shutil.copy(binary, executable)
    (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": "org.stfcmod.reopen." + binary.parent.name,
        "CFBundleExecutable": binary.name,
        "CFBundleName": "Reopen Probe",
        "CFBundleVersion": version,
        "CFBundleShortVersionString": version + ".0",
        "CFBundlePackageType": "APPL",
        "NSPrincipalClass": "NSApplication",
    }))
    subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", "--timestamp=none", app],
                   check=True, timeout=15)
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", app], check=True, timeout=15)
    return executable


def observe(root, old):
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        for error in root.glob("failure.*"):
            raise RuntimeError(error.read_text())
        starts = sorted(root.glob("start.*"))
        if len(starts) > 2:
            raise RuntimeError("More than one replacement launched")
        status = old.poll()  # Reap our child before asking the replacement for its AppKit inventory.
        if status is not None:
            if status != 0 or not (root / f"requested.{old.pid}").exists():
                raise RuntimeError(f"Original launcher exited unexpectedly, status {status}")
            if not (root / "inspect").exists():
                (root / "inspect").touch()
            for ready in root.glob("ready.*"):
                new = int(ready.suffix[1:])
                if new <= 1 or new == old.pid or set(starts) != {root / f"start.1.{old.pid}", root / f"start.2.{new}"}:
                    raise RuntimeError("Expected exactly one original and one updated launcher")
                os.kill(new, 0)  # Existence check only. No signal is delivered.
                return new
        time.sleep(0.1)
    raise TimeoutError("Timed out waiting for AppKit launch, old process exit or singleton replacement")


def run(root):
    binary = compile_probe(root)
    original = make_app(binary, "Reopen Probe.app", "1")
    make_app(binary, "Staged.app", "2")
    old = subprocess.Popen([original, "--probe-original"])
    print(f"Started original PID {old.pid}", flush=True)
    try:
        new = observe(root, old)
        print("Handoff events:", sorted(p.name for p in root.iterdir()), flush=True)
    except BaseException:
        print("Fixture files:", sorted(p.name for p in root.iterdir()), flush=True)
        raise
    finally:
        (root / "stop").touch()
        if old.poll() is None:
            old.kill()  # Only the original child of this test.
            old.wait(timeout=5)
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        try:
            os.kill(new, 0)
        except ProcessLookupError:
            print(f"PASS {os.uname().machine}: failure history cleared and one Reopen from SwiftUI sheet, "
                  f"old PID {old.pid} exited cleanly, only PID {new} remained before cleanup", flush=True)
            return
        time.sleep(0.1)
    raise TimeoutError("Replacement did not exit on fixture shutdown")


if __name__ == "__main__":
    if sys.platform != "darwin":
        raise SystemExit("Requires a macOS runner with an AppKit session")
    with tempfile.TemporaryDirectory() as directory:
        fixture = Path(directory).resolve() / ("probe" + uuid.uuid4().hex)
        fixture.mkdir(mode=0o700)
        run(fixture)
