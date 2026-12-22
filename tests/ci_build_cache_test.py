"""Actions cache measurements and save decisions without network access."""

from pathlib import Path
import json
import os
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


CACHE_SCRIPT = Path(__file__).resolve().parents[1] / "scripts/ci-build-cache.py"
API = runpy.run_path(str(CACHE_SCRIPT))
RETENTION = runpy.run_path(str(Path(__file__).resolve().parents[1] / "scripts/retain-zig-caches.py"))
report = API["report"]
MIB = API["MIB"]


class NativeCpuTest(unittest.TestCase):
    @patch("subprocess.check_output")
    def test_only_native_cpu_and_stable_feature_digest(self, command):
        sample = (b'.name = "catalog", .native = .{ .triple = "x86_64-linux-gnu", '
                  b'.cpu = .{ .name = "znver3", .features = .{ "aes", "avx" } } }')
        command.return_value = sample
        result = API["native_cpu"]()
        self.assertRegex(result, r"^Zig native CPU: znver3 \(x86_64-linux-gnu, features [0-9a-f]{12}\)\.$")
        command.return_value = sample.replace(b'"aes", "avx"', b'"avx",\r\n "aes"')
        self.assertEqual(result, API["native_cpu"]())
        command.return_value = sample.replace(b'"avx"', b'"avx2"')
        self.assertNotEqual(result, API["native_cpu"]())

    @patch("subprocess.check_output")
    def test_unavailable_cpu_is_optional(self, command):
        command.return_value = b'.name = "catalog"'
        self.assertIsNone(API["native_cpu"]())
        for exc in (FileNotFoundError(), subprocess.TimeoutExpired("zig", 5), subprocess.CalledProcessError(1, "zig")):
            command.side_effect = exc
            self.assertIsNone(API["native_cpu"]())


class CacheTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.path = self.root / ".zig-cache"
        self.env = {"CACHE_PATH": str(self.path)}

    def test_empty_and_missing_are_never_saved(self):
        message, outputs = report(self.env)
        self.assertIn("no restore", message)
        self.assertEqual(outputs, {"bytes": 0})
        self.assertEqual(report(dict(self.env, CACHE_MATCHED="true"))[1], {})
        self.env["CACHE_LIMIT_MIB"] = "1"
        self.assertEqual(report(self.env)[1], {})
        self.path.mkdir()
        self.assertEqual(report(self.env)[1], {})

    def test_exact_or_fallback_restore_and_growth(self):
        self.path.mkdir()
        (self.path / "file").write_bytes(b"x" * (MIB // 2))
        self.env["CACHE_MATCHED"] = "true"
        message, outputs = report(self.env)
        self.assertIn("fallback hit", message)
        self.assertEqual(outputs["bytes"], MIB // 2)
        self.assertIn("exact hit", report(dict(self.env, CACHE_EXACT="true"))[0])
        self.env.update(CACHE_START_BYTES=str(outputs["bytes"]), CACHE_LIMIT_MIB="1")
        (self.path / "o").mkdir()
        (self.path / "o" / "file").write_bytes(b"x" * (MIB // 2))
        message, outputs = report(self.env)
        self.assertIn("2 files (+0.5 MiB)", message)
        self.assertEqual(outputs, {"within_limit": "true"})
        self.assertIn("no save needed", report(dict(self.env, CACHE_EXACT="true"))[0])
        self.assertIn("Pull request, restore only", report(dict(self.env, GITHUB_EVENT_NAME="pull_request"))[0])
        (self.path / "one-more").write_bytes(b"x")
        message, outputs = report(self.env)
        self.assertIn("Over limit", message)
        self.assertIn("1,048,577 bytes", message)
        self.assertEqual(outputs, {})
        self.assertNotIn(str(self.path), message)

    def test_profiles_packages_are_reported_separately(self):
        self.path.mkdir()
        (self.path / "file").write_bytes(b"x" * MIB)
        message, _ = report(dict(self.env, CACHE_PROFILES="true", CACHE_LIMIT_MIB="256",
                                 CACHE_START_BYTES=str(2 * MIB)))
        self.assertIn("Profiles packages", message)
        self.assertIn("-1.0 MiB", message)
        self.assertIn("256 MiB", message)

    def test_only_oversized_push_fallback_requests_refresh(self):
        self.path.mkdir()
        (self.path / "large").write_bytes(b"x" * (MIB + 1))
        env = dict(self.env, CACHE_LIMIT_MIB="1", CACHE_START_BYTES="42", CACHE_EXACT="false", GITHUB_EVENT_NAME="push")
        self.assertEqual(report(env)[1], {"refresh": "true"})
        for change in ({"CACHE_START_BYTES": "0"}, {"CACHE_START_BYTES": ""}, {"CACHE_EXACT": "true"},
                       {"CACHE_EXACT": ""}, {"CACHE_PROFILES": "true"}, {"GITHUB_EVENT_NAME": "pull_request"},
                       {"GITHUB_EVENT_NAME": "workflow_dispatch"}):
            with self.subTest(change=change):
                self.assertEqual(report({**env, **change})[1], {})

    def test_fresh_build_can_save_and_an_exact_rerun_still_wins(self):
        env = dict(self.env, CACHE_REFRESH="true")
        message, outputs = report(env)
        self.assertIn("refreshing", message)
        self.assertEqual(outputs, {"bytes": 0})
        self.path.mkdir()
        (self.path / "new").write_bytes(b"zig")
        self.assertIn("exact hit", report(dict(env, CACHE_EXACT="true"))[0])
        env.update(GITHUB_EVENT_NAME="push", CACHE_START_BYTES="0", CACHE_LIMIT_MIB="1")
        self.assertEqual(report(env)[1], {"within_limit": "true"})

    def test_refresh_marker_collision_preserves_file_and_reports_failure(self):
        self.path.mkdir()
        (self.path / "large").write_bytes(b"x" * (MIB + 1))
        marker = self.root / ".zig-cache-refresh"
        marker.write_text("existing")
        summary, output = self.root / "summary", self.root / "output"
        output.touch()
        env = dict(os.environ, **self.env, CACHE_LIMIT_MIB="1", CACHE_START_BYTES="42", CACHE_EXACT="false",
                   CACHE_PROFILES="false", GITHUB_EVENT_NAME="push", GITHUB_OUTPUT=str(output),
                   GITHUB_STEP_SUMMARY=str(summary))
        log = subprocess.check_output([sys.executable, "-I", str(CACHE_SCRIPT)], cwd=self.root, env=env, text=True)
        self.assertEqual(marker.read_text(), "existing")
        self.assertEqual(output.read_text(), "")
        self.assertEqual(summary.read_text(), log)
        self.assertIn("Unable to create", log)
        self.assertNotIn("requesting", log.lower())

    def test_links_cannot_expand_measurement_outside_cache(self):
        external = self.root / "outside"
        external.mkdir()
        (external / "large").write_bytes(b"x" * MIB)
        try:
            self.path.symlink_to(external, target_is_directory=True)
        except OSError as error:
            self.skipTest(str(error))
        self.assertEqual(report(self.env)[1], {})
        self.path.unlink()
        self.path.mkdir()
        (self.path / "link").symlink_to(external, target_is_directory=True)
        self.assertLess(report(self.env)[1]["bytes"], MIB)


class RetentionTest(unittest.TestCase):
    ref = "refs/heads/play"
    sha = "c" * 40

    def snapshot(self, index, platform="build-mac-macOS-X64", **changes):
        return dict({"ref": self.ref, "id": index, "version": "archive-format", "size_in_bytes": 42,
                     "created_at": f"2026-12-21T00:00:{index:02}.000000Z",
                     "key": f"stfc-zig-build-v1-{platform}-0.16.0-" + chr(96 + index) * 40}, **changes)

    def plan(self, entries):
        return RETENTION["obsolete"](entries, self.ref, self.sha, "0.16.0")

    def test_keep_two_distinct_snapshots_only_after_replacement(self):
        for platform in ("build-mac-macOS-X64", "build-mac-macOS-ARM64", "test-linux-Linux-X64",
                         "build-win-Windows-X64", "cross-win-Linux-X64"):
            old, fallback, latest, newer = [self.snapshot(n, platform) for n in range(1, 5)]
            self.assertEqual(self.plan([latest, latest, fallback]), [])
            self.assertEqual(self.plan([fallback, latest, old, latest, old]), [old])
            self.assertEqual(self.plan([old, fallback, latest, newer]), [])

    def test_skip_other_scopes_and_incomplete_saves(self):
        old, fallback, latest = [self.snapshot(n) for n in range(1, 4)]
        for change in ({"ref": "refs/heads/main"}, {"version": "different"}, {"size_in_bytes": 0},
                       {"key": "refresh-play-" + latest["key"]}, {"key": "stfc-profiles-xmake-v1-abc"},
                       {"key": latest["key"].replace("0.16.0", "0.17.0")}, {"key": latest["key"] + "-other"},
                       {"key": latest["key"].replace("macOS-X64", "macOS-ARM64")}):
            self.assertEqual(self.plan([old, fallback, {**latest, **change}]), [])
        with self.assertRaises(ValueError):
            self.plan([{**old, "id": "42/bad"}, fallback, latest])

    @patch("builtins.print")
    @patch("subprocess.run")
    @patch("subprocess.check_output")
    def test_pagination_dry_run_and_guarded_apply(self, listing, delete, _print):
        old, fallback, latest = [self.snapshot(n) for n in range(1, 4)]
        listing.return_value = json.dumps([{"actions_caches": [latest, fallback]},
                                           {"actions_caches": [fallback, old]}])
        env = dict(GITHUB_EVENT_NAME="push", GITHUB_REPOSITORY=RETENTION["REPO"], GITHUB_REF=self.ref,
                   GITHUB_SHA=self.sha, ZIG_VERSION="0.16.0")
        with patch.dict(os.environ, env), patch("sys.argv", ["retain"]):
            RETENTION["main"]()
            delete.assert_not_called()
        with patch.dict(os.environ, env), patch("sys.argv", ["retain", "--apply"]):
            RETENTION["main"]()
            delete.assert_called_once_with(["gh", "api", "--method", "DELETE",
                                            "repos/Guffawaffle/stfc-mod/actions/caches/1"], check=True)
            for change in ({"GITHUB_EVENT_NAME": "pull_request"}, {"GITHUB_REF": "refs/heads/topic"},
                           {"GITHUB_REPOSITORY": "other/repo"}, {"GITHUB_SHA": "short"}):
                with patch.dict(os.environ, change), patch("sys.stderr"), self.assertRaises(SystemExit):
                    RETENTION["main"]()
            self.assertEqual(listing.call_count, 2)
            self.assertEqual(delete.call_count, 1)


if __name__ == "__main__":
    unittest.main()
