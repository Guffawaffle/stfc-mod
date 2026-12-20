"""Actions cache measurements and save decisions without network access."""

from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest
from unittest.mock import patch


API = runpy.run_path(str(Path(__file__).resolve().parents[1] / "scripts/ci-build-cache.py"))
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


if __name__ == "__main__":
    unittest.main()
