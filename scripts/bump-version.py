#!/usr/bin/env python3

import argparse
import re
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent


def replace_pattern(path: str, pattern: str, replacement: str, expected: int = 1) -> None:
    file_path = ROOT / path
    content = file_path.read_text(encoding="utf-8")
    updated, count = re.subn(pattern, replacement, content, flags=re.MULTILINE)
    if count != expected:
        raise SystemExit(f"{path}: expected {expected} version match(es), found {count}")
    file_path.write_text(updated, encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description="Set the ScoreTracker version everywhere.")
    parser.add_argument("version", nargs="?", help="New version, such as 1.0.0 (default: next patch version).")
    parser.add_argument("--dry-run", action="store_true", help="Print the next version without editing files.")
    args = parser.parse_args()

    current = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", current)
    if match is None:
        raise SystemExit(f"VERSION is not a numeric semantic version: {current}")

    major, minor, patch = (int(part) for part in match.groups())
    next_version = args.version or f"{major}.{minor}.{patch + 1}"
    if re.fullmatch(r"\d+\.\d+\.\d+", next_version) is None:
        raise SystemExit(f"Not a numeric semantic version: {next_version}")
    if args.dry_run:
        print(next_version)
        return

    replace_pattern("VERSION", rf"^{re.escape(current)}$", next_version)
    replace_pattern(
        "src/plugin.cfg",
        rf'(^version = "){re.escape(current)}("$)',
        rf"\g<1>{next_version}\g<2>",
    )
    replace_pattern(
        "companion/package.json",
        rf'("name": "vpx-scoretracker-viewer",\n  "private": true,\n  "version": "){re.escape(current)}(")',
        rf"\g<1>{next_version}\g<2>",
    )
    replace_pattern(
        "companion/package-lock.json",
        rf'("name": "vpx-scoretracker-viewer",\n\s+"version": "){re.escape(current)}(")',
        rf"\g<1>{next_version}\g<2>",
        expected=2,
    )
    subprocess.run(["python3", str(ROOT / "scripts/check-version.py")], check=True)
    print(f"Bumped ScoreTracker {current} -> {next_version}")


if __name__ == "__main__":
    main()
