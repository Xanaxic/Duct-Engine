#!/usr/bin/env python3
"""Require the repo-pinned clang-format version and dry-run owned C/C++ sources.

Usage:
    python tools/check_clang_format.py --root .
    python tools/check_clang_format.py --root . --version-only
    python tools/check_clang_format.py --root . --files engine/core/error/error.h
    python tools/check_clang_format.py --root . --allow-empty
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path


PIN_RELATIVE_PATH = Path("tools") / "clang-format-version.txt"
SOURCE_ROOTS = ("engine", "editor-app", "runtime-app", "tests", "labs", "tools")
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
SKIP_DIR_NAMES = {
    ".git",
    ".pytest-managed",
    ".pytest_cache",
    "build",
    "Testing",
    "extern",
    "__pycache__",
    "vcpkg_installed",
}
VERSION_PATTERN = re.compile(r"(\d+\.\d+\.\d+)")
DRY_RUN_BATCH_SIZE = 32
CLANG_FORMAT_VIOLATION = "error: code should be clang-formatted"


def load_pinned_version(root: Path) -> str:
    pin_path = root / PIN_RELATIVE_PATH
    if not pin_path.is_file():
        raise FileNotFoundError(f"missing clang-format pin: {pin_path}")
    pinned = pin_path.read_text(encoding="utf-8").strip()
    if VERSION_PATTERN.fullmatch(pinned) is None:
        raise ValueError(f"invalid clang-format pin in {pin_path}: {pinned!r}")
    return pinned


def parse_clang_format_version(version_text: str) -> str:
    match = VERSION_PATTERN.search(version_text)
    if match is None:
        raise ValueError(f"unable to parse clang-format version: {version_text!r}")
    return match.group(1)


def resolve_clang_format(explicit: str | None) -> Path:
    if explicit:
        candidate = Path(explicit)
        if not candidate.is_file():
            raise FileNotFoundError(f"clang-format not found: {candidate}")
        return candidate

    found = shutil.which("clang-format")
    if found is None:
        raise FileNotFoundError(
            "clang-format is not on PATH. Install the version in "
            f"{PIN_RELATIVE_PATH.as_posix()} with "
            'python -m pip install "clang-format==<pin>"'
        )
    return Path(found)


def read_clang_format_version(binary: Path) -> str:
    result = subprocess.run(
        [str(binary), "--version"],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    output = (result.stdout or result.stderr).strip()
    if result.returncode != 0:
        raise RuntimeError(
            f"{binary} --version failed with exit {result.returncode}: {output}"
        )
    return parse_clang_format_version(output)


def is_generated_source(path: Path) -> bool:
    return ".generated." in path.name


def iter_format_sources(root: Path) -> list[Path]:
    sources: list[Path] = []
    for root_name in SOURCE_ROOTS:
        source_root = root / root_name
        if not source_root.is_dir():
            continue
        for path in source_root.rglob("*"):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            relative = path.relative_to(root)
            if any(part in SKIP_DIR_NAMES for part in relative.parts):
                continue
            if is_generated_source(path):
                continue
            sources.append(path)
    sources.sort()
    return sources


def resolve_requested_files(root: Path, files: list[str]) -> list[Path]:
    resolved: list[Path] = []
    for raw in files:
        path = Path(raw)
        if not path.is_absolute():
            path = root / path
        path = path.resolve()
        try:
            path.relative_to(root)
        except ValueError as exc:
            raise ValueError(f"file is outside --root: {raw}") from exc
        if not path.is_file():
            raise FileNotFoundError(f"source file not found: {raw}")
        resolved.append(path)
    return resolved


def collect_dirty_files(stderr_text: str) -> list[str]:
    dirty: list[str] = []
    seen: set[str] = set()
    for line in stderr_text.splitlines():
        if CLANG_FORMAT_VIOLATION not in line:
            continue
        file_name = line.split(":", 1)[0].replace("\\", "/")
        if file_name in seen:
            continue
        seen.add(file_name)
        dirty.append(file_name)
    return dirty


def dry_run_files(binary: Path, root: Path, files: list[Path]) -> list[str]:
    dirty: list[str] = []
    for index in range(0, len(files), DRY_RUN_BATCH_SIZE):
        batch = files[index : index + DRY_RUN_BATCH_SIZE]
        relative_paths = [path.relative_to(root).as_posix() for path in batch]
        result = subprocess.run(
            [str(binary), "--dry-run", "--Werror", *relative_paths],
            cwd=root,
            check=False,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        combined = f"{result.stderr}{result.stdout}"
        batch_dirty = collect_dirty_files(combined)
        dirty.extend(batch_dirty)
        if result.returncode != 0 and not batch_dirty:
            raise RuntimeError(
                f"clang-format --dry-run failed with exit {result.returncode}: "
                f"{combined.strip() or '<no output>'}"
            )
    return dirty


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."), help="repository root")
    parser.add_argument(
        "--clang-format",
        dest="clang_format",
        help="clang-format executable; defaults to PATH",
    )
    parser.add_argument(
        "--version-only",
        action="store_true",
        help="verify the pinned version without dry-running sources",
    )
    parser.add_argument(
        "--files",
        nargs="+",
        default=[],
        help="specific sources to dry-run instead of every owned C/C++ file",
    )
    parser.add_argument(
        "--allow-empty",
        action="store_true",
        help="accept a scan that finds no owned C/C++ source files",
    )
    args = parser.parse_args(argv)

    root = args.root.resolve()
    try:
        pinned = load_pinned_version(root)
        binary = resolve_clang_format(args.clang_format)
        actual = read_clang_format_version(binary)
    except (OSError, FileNotFoundError, ValueError, RuntimeError) as exc:
        print(str(exc))
        return 1

    if actual != pinned:
        print(
            f"clang-format version {actual} does not match pin {pinned} "
            f"({PIN_RELATIVE_PATH.as_posix()}). Install "
            f'python -m pip install "clang-format=={pinned}"'
        )
        return 1

    print(f"clang-format {actual} matches {PIN_RELATIVE_PATH.as_posix()}")
    if args.version_only:
        return 0

    try:
        files = (
            resolve_requested_files(root, args.files)
            if args.files
            else iter_format_sources(root)
        )
        if not files:
            print(f"Scanned 0 owned source file(s) under {root}.")
            if not args.allow_empty:
                print("Pass --allow-empty to accept an empty scan.")
                return 1
        dirty = dry_run_files(binary, root, files)
    except (OSError, FileNotFoundError, ValueError, RuntimeError) as exc:
        print(str(exc))
        return 1

    if dirty:
        print(f"clang-format {actual} would rewrite {len(dirty)} file(s):")
        for path in dirty:
            print(f"  {path}")
        return 1

    print(f"clang-format {actual} dry-run passed for {len(files)} file(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
