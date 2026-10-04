#!/usr/bin/env python3
"""List existing tests modified or deleted alongside implementation changes.

Existing tests are the specification; editing them in the same change as the implementation
needs a stated reason. New test files are not reported.
"""

import argparse
import subprocess
import sys
from pathlib import PurePosixPath


def is_test_path(path: str) -> bool:
    parts = PurePosixPath(path).parts
    if not parts:
        return False
    if parts[0] == "tests":
        return True
    return parts[0] == "tools" and "tests" in parts[1:-1]


def parse_name_status(output: str) -> tuple[list[str], list[str]]:
    """Return (edited existing tests, changed non-test paths) from `git diff --name-status`."""
    edited_tests: list[str] = []
    other_changes: list[str] = []
    for line in output.splitlines():
        fields = line.split("\t")
        if len(fields) < 2:
            continue
        status = fields[0][0]
        old_path = fields[1]
        new_path = fields[-1]
        if is_test_path(old_path) and status in "MDR":
            edited_tests.append(f"{status} {old_path}" if status != "R" else f"R {old_path} -> {new_path}")
        elif not is_test_path(new_path):
            other_changes.append(new_path)
    return edited_tests, other_changes


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", default="HEAD", help="diff base (default: HEAD, i.e. uncommitted)")
    parser.add_argument(
        "--strict",
        action="store_true",
        help="exit 1 when existing tests and implementation change together",
    )
    args = parser.parse_args()

    result = subprocess.run(
        ["git", "diff", "--name-status", "-M", args.base],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        print(result.stderr.strip(), file=sys.stderr)
        return 2

    edited_tests, other_changes = parse_name_status(result.stdout)
    if not edited_tests:
        print("No existing tests modified.")
        return 0

    print("Existing tests modified (state a reason for each):")
    for entry in edited_tests:
        print(f"  {entry}")
    if other_changes:
        print(f"Implementation/other paths changed in the same diff: {len(other_changes)}")
        return 1 if args.strict else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
