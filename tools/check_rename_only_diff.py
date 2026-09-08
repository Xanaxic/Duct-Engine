#!/usr/bin/env python3
"""Verify that the working tree differs from a git ref only by an approved rename map.

The map is a TSV file. Each line is either
    <old identifier>\t<new identifier>
or
    file\t<old repo path>\t<new repo path>
Lines starting with '#' are ignored.

Every changed file must be explained by the map: applying the identifier renames (whole-word) and
path renames (literal) to the base version must reproduce the working-tree version character for
character. Identifier and path replacements are simultaneous (one pass); A→B together with B→C
must not turn an original A into C. Line endings are unified to '\\n' only so Git blobs stored
as LF can be compared with autocrlf CRLF checkouts. Spaces, tabs, and comment newlines are not
ignored. Any other difference is reported and fails the check, so an executor cannot smuggle
behaviour changes into a rename batch.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

DEFAULT_ALLOWED_PATHS = ("tools/naming_budget_baseline.txt",)
IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


@dataclass
class RenameMap:
    identifiers: dict[str, str] = field(default_factory=dict)
    files: dict[str, str] = field(default_factory=dict)

    @classmethod
    def load(cls, path: Path) -> "RenameMap":
        result = cls()
        text = read_text(path)
        for number, raw in enumerate(text.splitlines(), start=1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            parts = [part.strip() for part in line.split("\t")]
            if parts[0] == "file" and len(parts) == 3:
                result.files[parts[1].replace("\\", "/")] = parts[2].replace("\\", "/")
                continue
            if len(parts) == 2 and IDENTIFIER.match(parts[0]) and IDENTIFIER.match(parts[1]):
                if parts[0] == parts[1]:
                    raise ValueError(f"{path}:{number}: identity rename {parts[0]!r}")
                result.identifiers[parts[0]] = parts[1]
                continue
            raise ValueError(f"{path}:{number}: malformed rename row {raw!r}")
        return result

    def apply(self, text: str) -> str:
        path_replacements: dict[str, str] = {}
        for old_path, new_path in self.files.items():
            path_replacements[old_path] = new_path
            old_name, new_name = Path(old_path).name, Path(new_path).name
            if old_name != new_name:
                path_replacements[old_name] = new_name
        if path_replacements:
            alternation = "|".join(
                re.escape(old) for old in sorted(path_replacements, key=len, reverse=True)
            )
            text = re.sub(alternation, lambda match: path_replacements[match.group(0)], text)
        if self.identifiers:
            alternation = "|".join(
                re.escape(old) for old in sorted(self.identifiers, key=len, reverse=True)
            )
            pattern = re.compile(rf"\b(?:{alternation})\b")
            text = pattern.sub(lambda match: self.identifiers[match.group(0)], text)
        return text

    def literal_hits(self, text: str) -> list[str]:
        hits = []
        for old in self.identifiers:
            for match in re.finditer(rf'"[^"\n]*\b{re.escape(old)}\b[^"\n]*"', text):
                hits.append(match.group(0))
        return hits


def read_text(path: Path) -> str:
    with open(path, encoding="utf-8", newline="") as handle:
        return handle.read()


def git(root: Path, *args: str) -> str:
    completed = subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)
    return completed.stdout.decode("utf-8")


def canonical_newlines(text: str) -> str:
    return text.replace("\r\n", "\n").replace("\r", "\n")


def changed_files(root: Path, base: str) -> dict[str, tuple[str, str | None]]:
    """Map working-tree path -> (status, old path). Status is one of A, M, D, R."""
    result: dict[str, tuple[str, str | None]] = {}
    for line in git(root, "diff", "--name-status", "-M", base).splitlines():
        parts = line.split("\t")
        status = parts[0][0]
        if status == "R":
            result[parts[2]] = ("R", parts[1])
        elif status in {"A", "M", "D"}:
            result[parts[1]] = (status, None)
        else:
            result[parts[-1]] = ("M", None)
    for line in git(root, "ls-files", "--others", "--exclude-standard").splitlines():
        result.setdefault(line, ("A", None))
    return result


def first_difference(expected: str, actual: str, width: int = 60) -> str:
    limit = min(len(expected), len(actual))
    index = next((i for i in range(limit) if expected[i] != actual[i]), limit)
    start = max(0, index - width // 2)
    return (
        f"expected …{expected[start:index + width]}…\n"
        f"  actual …{actual[start:index + width]}…"
    )


def base_text(root: Path, base: str, path: str) -> str | None:
    try:
        return git(root, "show", f"{base}:{path}")
    except subprocess.CalledProcessError:
        return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--map", type=Path, required=True, help="TSV rename map")
    parser.add_argument("--base", default="HEAD", help="git ref to compare against")
    parser.add_argument(
        "--allow",
        action="append",
        default=[],
        help="repo path that may change freely (default: the naming baseline and the map itself)",
    )
    args = parser.parse_args()

    root = args.root.resolve()
    rename_map = RenameMap.load(root / args.map)
    allowed = set(DEFAULT_ALLOWED_PATHS) | set(args.allow) | {args.map.as_posix()}

    failures: list[str] = []
    warnings: list[str] = []
    explained = 0
    changes = changed_files(root, args.base)
    mapped_targets = {new: old for old, new in rename_map.files.items()}

    for path, (status, old_path) in sorted(changes.items()):
        if path in allowed:
            continue
        if status == "D":
            if path not in rename_map.files:
                failures.append(f"{path}: deleted but not listed as a file rename in the map")
                continue
            target = rename_map.files[path]
            if not (root / target).is_file():
                failures.append(f"{path}: deleted but has no mapped target file")
            continue
        if status == "A":
            source_path = mapped_targets.get(path)
            if source_path is None:
                failures.append(f"{path}: new file is not the target of a file rename in the map")
                continue
            old_path = source_path
        if status == "R" and rename_map.files.get(old_path or "") != path:
            failures.append(f"{old_path} -> {path}: file rename is not in the map")
            continue

        before = base_text(root, args.base, old_path or path)
        if before is None:
            failures.append(f"{path}: cannot read base version of {old_path or path}")
            continue
        after = read_text(root / path)

        expected = rename_map.apply(before)
        expected_cmp = canonical_newlines(expected)
        before_cmp = canonical_newlines(before)
        after_cmp = canonical_newlines(after)
        if expected_cmp == before_cmp and status != "R":
            failures.append(f"{path}: changed, but no rename from the map applies to it")
            continue
        if expected_cmp != after_cmp:
            failures.append(
                f"{path}: differs from base by more than the rename map\n  "
                + first_difference(expected_cmp, after_cmp)
            )
            continue
        explained += 1
        for literal in rename_map.literal_hits(before):
            warnings.append(f"{path}: rename touches string literal {literal}")

    for warning in warnings:
        print(f"warning: {warning}")
    for failure in failures:
        print(f"error: {failure}")
    if failures:
        print(f"rename-only diff: {len(failures)} file(s) not explained by {args.map}")
        return 1
    print(
        f"rename-only diff: {explained} changed file(s) fully explained by {args.map}"
        + (f", {len(warnings)} string literal warning(s) need review" if warnings else "")
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
