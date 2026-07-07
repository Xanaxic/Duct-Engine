#!/usr/bin/env python3
"""UI architecture guard for the editor/product/lab split.

This checker protects the UI industrial refactor contract:
  - product code must not depend on labs
  - Project Manager visual drawing lives in editor_surfaces
  - UI Lab owns fixtures and harnesses only
  - shared surfaces must not own product controller or platform workflow logic

Usage:
    python tools/check_ui_architecture_boundaries.py [--root DIR]
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable


SKIP_DIR_NAMES = {
    ".git",
    "build",
    "Testing",
    "extern",
}

SOURCE_SUFFIXES = {
    ".c",
    ".cc",
    ".cpp",
    ".h",
    ".hpp",
    ".inl",
    ".md",
    ".txt",
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+([<"][^>"]+[>"])')


@dataclass(frozen=True)
class Violation:
    file: str
    line: int
    text: str
    description: str


@dataclass(frozen=True)
class FilePatternRule:
    rel_path: str
    patterns: tuple[tuple[str, str], ...]


FILE_PATTERN_RULES = (
    FilePatternRule(
        "editor-app/app/manager/project_manager_render_path.cpp",
        (
            ("DuctProjectRow(", "ProjectManagerRenderPath must not own row visual drawing"),
            (
                "SearchBox(",
                "ProjectManagerRenderPath must not own manager body search visual drawing",
            ),
        ),
    ),
    FilePatternRule(
        "labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp",
        (
            ("DuctProjectRow(", "UI Lab workspace surfaces must not duplicate manager rows"),
            ("SearchBox(", "UI Lab workspace surfaces must not duplicate manager search UI"),
            ("BeginPopupModal", "UI Lab workspace surfaces must not own manager modal UI"),
            ("##manager_", "UI Lab workspace surfaces must not own manager modal IDs"),
            ("##modal_", "UI Lab workspace surfaces must not own manager modal IDs"),
        ),
    ),
    FilePatternRule(
        "engine/ui/editor_surfaces/project_manager_surface.cpp",
        (
            (
                "ProjectManagerController",
                "shared ProjectManagerSurface must not depend on product controller logic",
            ),
            (
                "BeginOpenFileDialog",
                "shared ProjectManagerSurface must not start platform file dialogs",
            ),
            (
                "BeginSelectFolderDialog",
                "shared ProjectManagerSurface must not start platform folder dialogs",
            ),
            ("RequestQuit", "shared ProjectManagerSurface must not control application lifetime"),
        ),
    ),
)


def _repo_files(root: Path) -> Iterable[Path]:
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [name for name in dirnames if name not in SKIP_DIR_NAMES]
        for filename in filenames:
            path = Path(dirpath) / filename
            if path.suffix in SOURCE_SUFFIXES:
                yield path


def _read_lines(path: Path) -> list[str]:
    try:
        return path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []


def _check_product_lab_includes(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("engine/")
        or rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("tests/")
    ):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        match = INCLUDE_RE.match(line)
        if not match:
            continue
        include_text = match.group(1)
        if '"labs/' in include_text:
            violations.append(
                Violation(
                    rel,
                    line_no,
                    include_text,
                    "product and tests must not include labs headers",
                )
            )
    return violations


def _check_literal_patterns(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for rule in FILE_PATTERN_RULES:
        path = root / rule.rel_path
        if not path.exists():
            continue
        for line_no, line in enumerate(_read_lines(path), start=1):
            for pattern, description in rule.patterns:
                if pattern in line:
                    violations.append(Violation(rule.rel_path, line_no, pattern, description))
    return violations


def check_root(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for path in _repo_files(root):
        violations.extend(_check_product_lab_includes(path, root))
    violations.extend(_check_literal_patterns(root))
    return violations


def main() -> int:
    parser = argparse.ArgumentParser(description="Check editor UI architecture boundaries")
    parser.add_argument("--root", default=None, help="Project root directory")
    args = parser.parse_args()

    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    if not root.is_dir():
        print(f"Error: root directory not found: {root}", file=sys.stderr)
        return 1

    print(f"Checking UI architecture boundaries in: {root}")
    violations = check_root(root)
    if violations:
        print(f"FOUND {len(violations)} VIOLATION(S):\n")
        for violation in violations:
            print(f"  {violation.file}:{violation.line}")
            print(f"    {violation.text}")
            print(f"    Rule: {violation.description}")
            print()
        return 1

    print("All UI architecture boundaries clean. No violations found.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
