#!/usr/bin/env python3
"""Reject forbidden production error sentinels in Duct C/C++ sources."""

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path


PRODUCTION_ROOTS = ("engine", "editor-app", "runtime-app", "tools")
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
SKIP_DIR_NAMES = {".git", "build", "extern", "tests", "__pycache__"}
FORBIDDEN_TOKENS = ("ErrorCode::Unknown", "ErrorSubsystem::Unspecified")
ALLOWED_LINES = {
    (Path("engine/core/error/error.cpp"), "ErrorCode::Unknown"): re.compile(
        r"^\s*case\s+ErrorCode::Unknown\s*:\s*$"
    ),
    (Path("engine/core/error/error.cpp"), "ErrorSubsystem::Unspecified"): re.compile(
        r"^\s*case\s+ErrorSubsystem::Unspecified\s*:\s*$"
    ),
}


@dataclass(frozen=True)
class Violation:
    path: Path
    line: int
    message: str


def iter_production_sources(root: Path):
    for root_name in PRODUCTION_ROOTS:
        source_root = root / root_name
        if not source_root.is_dir():
            continue
        for path in source_root.rglob("*"):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            if any(part in SKIP_DIR_NAMES for part in path.relative_to(root).parts):
                continue
            yield path


def is_allowed(relative_path: Path, token: str, line: str) -> bool:
    pattern = ALLOWED_LINES.get((relative_path, token))
    return pattern is not None and pattern.fullmatch(line) is not None


def check_root(root: Path) -> list[Violation]:
    root = root.resolve()
    violations = []
    for path in iter_production_sources(root):
        relative_path = path.relative_to(root)
        for line_number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
            for token in FORBIDDEN_TOKENS:
                if token in line and not is_allowed(relative_path, token, line):
                    violations.append(
                        Violation(
                            path=relative_path,
                            line=line_number,
                            message=f"production source uses forbidden {token}",
                        )
                    )
    return violations


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."), help="repository root")
    args = parser.parse_args()

    violations = check_root(args.root)
    if violations:
        print("Error policy violations:")
        for violation in violations:
            print(f"  {violation.path}:{violation.line}: {violation.message}")
        return 1

    print("Error policy check passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
