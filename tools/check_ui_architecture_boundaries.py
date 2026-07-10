#!/usr/bin/env python3
"""UI architecture guard for the editor/product/lab split.

This checker protects the editor UI ownership contract:
  - product code must not depend on labs
  - Project Manager visual drawing lives in editor_surfaces
  - DGUI Lab remains DGUI QA only; legacy product shell paths must not reappear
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
PROJECT_MANAGER_SURFACE_INTERNAL_ACTIONS_HEADER = (
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
)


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


@dataclass(frozen=True)
class DirectoryPatternRule:
    rel_prefix: str
    patterns: tuple[tuple[str, str], ...]


PROJECT_MANAGER_VISUAL_PATTERNS = (
    ("DuctPanelHeader(", "Project Manager visual shell must live in shared surface"),
    ("DuctTextButton(", "Project Manager action buttons must live in shared surface"),
    ("DuctFeedbackBanner(", "Project Manager feedback banners must live in shared surface"),
    ("DuctEmptyState(", "Project Manager empty state must live in shared surface"),
    ("DuctProjectRow(", "Project Manager rows must live in shared surface"),
    ("SearchBox(", "Project Manager search UI must live in shared surface"),
    ("BeginPopupModal", "Project Manager modal UI must live in shared surface"),
    ("##manager_", "Project Manager modal IDs must live in shared surface"),
    ("##modal_", "Project Manager modal IDs must live in shared surface"),
)


DIRECTORY_PATTERN_RULES = (
    DirectoryPatternRule(
        "editor-app/app/manager/",
        PROJECT_MANAGER_VISUAL_PATTERNS,
    ),
)

PROJECT_MANAGER_VISUAL_PATTERN_EXCEPTIONS = {
    "editor-app/app/manager/project_manager_visual_preview.cpp": {
        "BeginPopupModal",
    },
}

LEGACY_UI_LAB_PRODUCT_SHELL_PREFIXES = (
    "labs/ui_lab/",
    "labs/ui/dgui_lab/workspace/",
    "labs/ui/dgui_lab/surfaces/project_manager_",
    "labs/ui/dgui_lab/surfaces/editor_shell_lab_host",
    "labs/ui/dgui_lab/surfaces/chrome_visual_matrix",
    "labs/ui/dgui_lab/windows/widget_inspector",
)

FILE_PATTERN_RULES = (
    FilePatternRule(
        "labs/ui/dgui_lab/windows/toolbar_gallery_window.cpp",
        (
            (
                "EditorIconRole::DuctLogo",
                "Toolbar gallery must not use the logo placeholder for missing semantic tool SVG icons",
            ),
        ),
    ),
    FilePatternRule(
        "labs/ui/dgui_lab/windows/button_gallery_window.cpp",
        (
            (
                "EditorIconRole::DuctLogo",
                "Button gallery must not use the logo placeholder for missing semantic action SVG icons",
            ),
        ),
    ),
    FilePatternRule(
        "labs/ui/dgui_lab/windows/dgui_foundation_window.cpp",
        (
            (
                "EditorIconRole::DuctLogo",
                "DGUI foundation gallery must not use the logo placeholder for missing semantic action SVG icons",
            ),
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

ALLOWED_PROJECT_MANAGER_SURFACE_PATHS = {
    "engine/ui/editor_surfaces/project_manager_surface.h",
    "engine/ui/editor_surfaces/project_manager_surface.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h",
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_model.h",
    "engine/ui/editor_surfaces/project_manager_surface_model.cpp",
    "editor-app/app/manager/project_manager_surface_adapter.h",
    "editor-app/app/manager/project_manager_surface_adapter.cpp",
}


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


def _check_project_manager_surface_internal_includes(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("labs/")
    ):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        match = INCLUDE_RE.match(line)
        if not match:
            continue
        include_text = match.group(1)
        include_path = include_text.strip('<>"')
        if include_path == PROJECT_MANAGER_SURFACE_INTERNAL_ACTIONS_HEADER:
            violations.append(
                Violation(
                    rel,
                    line_no,
                    include_text,
                    "product and lab code must not include the ProjectManagerSurface internal action seam",
                )
            )
    return violations


def _check_literal_patterns(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for path in _repo_files(root):
        rel = path.relative_to(root).as_posix()
        for rule in DIRECTORY_PATTERN_RULES:
            if not rel.startswith(rule.rel_prefix):
                continue
            for line_no, line in enumerate(_read_lines(path), start=1):
                for pattern, description in rule.patterns:
                    if pattern in PROJECT_MANAGER_VISUAL_PATTERN_EXCEPTIONS.get(rel, set()):
                        continue
                    if pattern in line:
                        violations.append(Violation(rel, line_no, pattern, description))
    for rule in FILE_PATTERN_RULES:
        path = root / rule.rel_path
        if not path.exists():
            continue
        for line_no, line in enumerate(_read_lines(path), start=1):
            for pattern, description in rule.patterns:
                if pattern in line:
                    violations.append(Violation(rule.rel_path, line_no, pattern, description))
    return violations


def _check_duplicate_project_manager_surface_files(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("engine/")
        or rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("labs/")
    ):
        return []
    if rel in ALLOWED_PROJECT_MANAGER_SURFACE_PATHS:
        return []
    if "project_manager_surface" not in path.stem:
        return []
    return [
        Violation(
            rel,
            1,
            path.name,
            "ProjectManagerSurface must have one shared implementation in engine/ui/editor_surfaces",
        )
    ]


def _check_legacy_dgui_lab_product_shell_path(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not any(rel.startswith(prefix) for prefix in LEGACY_UI_LAB_PRODUCT_SHELL_PREFIXES):
        return []
    return [
        Violation(
            rel,
            1,
            path.name,
            "legacy DGUI Lab product shell paths must not be reintroduced",
        )
    ]


def _check_project_manager_empty_state_icon_placeholder(root: Path) -> list[Violation]:
    rel = "engine/ui/editor_surfaces/project_manager_surface.cpp"
    path = root / rel
    if not path.exists():
        return []

    violations: list[Violation] = []
    in_empty_state_desc = False
    for line_no, line in enumerate(_read_lines(path), start=1):
        if "DuctEmptyStateDesc{" in line:
            in_empty_state_desc = True

        if in_empty_state_desc:
            if "EditorIconRole::DuctLogo" in line:
                violations.append(
                    Violation(
                        rel,
                        line_no,
                        "EditorIconRole::DuctLogo",
                        "Project Manager empty state must not use the logo placeholder icon",
                    )
                )
            if ".hasIcon = true" in line:
                violations.append(
                    Violation(
                        rel,
                        line_no,
                        ".hasIcon = true",
                        "Project Manager empty state must remain text-only until an approved semantic icon exists",
                    )
                )

        if in_empty_state_desc and ("};" in line or "});" in line):
            in_empty_state_desc = False

    return violations


def check_root(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for path in _repo_files(root):
        violations.extend(_check_product_lab_includes(path, root))
        violations.extend(_check_project_manager_surface_internal_includes(path, root))
        violations.extend(_check_duplicate_project_manager_surface_files(path, root))
        violations.extend(_check_legacy_dgui_lab_product_shell_path(path, root))
    violations.extend(_check_literal_patterns(root))
    violations.extend(_check_project_manager_empty_state_icon_placeholder(root))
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
