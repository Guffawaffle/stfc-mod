"""Retain two generations of a branch's Zig archives after a successful push."""

import argparse
from collections import defaultdict
from datetime import datetime
import json
import os
import re
import subprocess
from urllib.parse import urlencode


REPO = "Guffawaffle/stfc-mod"
BRANCHES = {"refs/heads/" + branch for branch in ("main", "dev", "play", "play-dev")}
ARCHIVE = re.compile(
    r"stfc-zig-build-v1-(build-win-Windows-X64|build-mac-macOS-(?:ARM64|X64)|(?:test-linux|cross-win)-Linux-X64)"
    r"-(\d+\.\d+\.\d+)-([0-9a-f]{40})"
)


def obsolete(entries, ref, sha, zig):
    # Pagination can overlap if a concurrent run saves another archive.
    families = defaultdict(dict)
    for entry in entries:
        match = ARCHIVE.fullmatch(entry["key"])
        if entry["ref"] != ref or not match or match[2] != zig:
            continue
        if type(entry["id"]) is not int or entry["id"] <= 0:
            raise ValueError("Invalid cache ID")
        if entry["size_in_bytes"] > 0:
            families[match[1], entry["version"]][entry["id"]] = entry

    def creation_order(entry):
        return datetime.fromisoformat(entry["created_at"].replace("Z", "+00:00")), entry["id"]

    result = []
    for family in families.values():
        snapshots = sorted(family.values(), key=creation_order, reverse=True)
        # Don't retire any fallback if the save was skipped, failed, isn't visible yet,
        # or a newer push has already refreshed this platform.
        if snapshots[0]["key"].endswith("-" + sha):
            result.extend(snapshots[2:])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply", action="store_true", help="Delete older snapshots by ID (default is dry run)")
    args = parser.parse_args()
    ref, sha = os.environ["GITHUB_REF"], os.environ["GITHUB_SHA"]
    if (os.environ["GITHUB_REPOSITORY"] != REPO or ref not in BRANCHES or not re.fullmatch("[0-9a-f]{40}", sha)
            or os.environ["GITHUB_EVENT_NAME"] != "push"):
        parser.error("Expected a fork integration branch push")

    endpoint = f"repos/{REPO}/actions/caches"
    query = urlencode({"ref": ref, "key": "stfc-zig-build-v1-", "per_page": 100})
    pages = json.loads(subprocess.check_output(["gh", "api", "--paginate", "--slurp", f"{endpoint}?{query}"]))
    entries = (entry for page in pages for entry in page["actions_caches"])
    old = obsolete(entries, ref, sha, os.environ["ZIG_VERSION"])
    size = sum(entry["size_in_bytes"] for entry in old)
    print(f"{'Retiring' if args.apply else 'Would retire'} {len(old)} Zig archives on {ref} ({size / 1024**3:.2f} GiB)")
    for entry in old:
        print(f"  {entry['id']} {entry['key']}")
        if args.apply:
            subprocess.run(["gh", "api", "--method", "DELETE", f"{endpoint}/{entry['id']}"], check=True)


if __name__ == "__main__":
    main()
