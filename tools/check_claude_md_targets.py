#!/usr/bin/env python3
"""CLAUDE.md target-list freshness checker for Duct Engine.

Verifies two things:
  1. The "Current CMake targets" list in CLAUDE.md matches the actual
     production/tool targets defined in CMakeLists.txt files.
     - Scans all CMakeLists.txt for add_library(<name> and add_executable(<name>.
     - Excludes test targets (files under tests/**) and bench targets (duct_bench_*).
     - Excludes the shared test helper (duct_test_shared).
  2. CLAUDE.md does NOT contain a hardcoded CTest count pattern
     (e.g. "93 CTest entries") — stale counts must stay out of the doc.

Usage:
    python tools/check_claude_md_targets.py [--root DIR]

Exit code: 0 if clean, 1 if violations found.
"""

import argparse
import os
import re
import sys
from pathlib import Path
from typing import List, Set, Tuple


# ---------------------------------------------------------------------------
# Patterns
# ---------------------------------------------------------------------------

# Matches: add_library(duct_foo  or  add_executable(duct_foo
# Captures the target name (first argument).
_ADD_TARGET_RE = re.compile(
    r'^\s*add_(?:library|executable)\s*\(\s*([A-Za-z0-9_]+)',
    re.MULTILINE,
)

# Matches a hardcoded test/CTest count that would go stale, e.g.
#   "93 CTest entries", "89 tests", "114 test executables", "120 unit tests".
# Counts must stay out of the doc — point readers at `ctest -N` instead.
_CTEST_COUNT_RE = re.compile(
    r'\b\d+\s+(?:CTest\s+entries|(?:unit\s+|integration\s+)?tests?(?:\s+executables?)?)\b',
    re.IGNORECASE,
)

# The section header that introduces the target list in CLAUDE.md
_TARGETS_SECTION_RE = re.compile(r'\*\*Current CMake targets\*\*')

# Extracts bare target names from the CLAUDE.md targets line.
# Targets are written as `duct_foo` (backtick-quoted) in the prose.
_CLAUDE_TARGET_RE = re.compile(r'`(duct_[A-Za-z0-9_]+)`')


# ---------------------------------------------------------------------------
# Exclusion rules
# ---------------------------------------------------------------------------

def _is_test_cmake(cmake_path: Path, root: Path) -> bool:
    """Return True if this CMakeLists.txt lives under tests/."""
    try:
        rel = cmake_path.relative_to(root)
    except ValueError:
        return False
    parts = rel.parts
    return len(parts) > 0 and parts[0] == 'tests'


def _is_bench_target(name: str) -> bool:
    """Return True for benchmark executables (duct_bench_*)."""
    return name.startswith('duct_bench_')


def _is_test_target(name: str) -> bool:
    """Return True for test executables/helpers (duct_test_* or duct_tests)."""
    return name.startswith('duct_test') or name == 'duct_tests'


def _is_shared_test_helper(name: str) -> bool:
    """Return True for the shared test interface library."""
    return name == 'duct_test_shared'


# ---------------------------------------------------------------------------
# Scanning
# ---------------------------------------------------------------------------

def collect_cmake_targets(root: Path) -> Set[str]:
    """Walk all CMakeLists.txt under root (excluding extern/ and build/) and
    return the set of production/tool target names."""
    targets: Set[str] = set()

    for dirpath, dirnames, filenames in os.walk(root):
        # Prune directories we never want to descend into
        dirnames[:] = [
            d for d in dirnames
            if d not in ('extern', 'build', '.git', '.cache')
        ]

        if 'CMakeLists.txt' not in filenames:
            continue

        cmake_path = Path(dirpath) / 'CMakeLists.txt'

        # Skip test CMakeLists entirely
        if _is_test_cmake(cmake_path, root):
            continue

        try:
            text = cmake_path.read_text(encoding='utf-8', errors='replace')
        except OSError:
            continue

        for m in _ADD_TARGET_RE.finditer(text):
            name = m.group(1)
            if _is_bench_target(name):
                continue
            if _is_test_target(name):
                continue
            if _is_shared_test_helper(name):
                continue
            targets.add(name)

    return targets


def collect_claude_targets(claude_md: Path) -> Tuple[Set[str], bool]:
    """Parse CLAUDE.md and return (set_of_target_names, section_found).

    Looks for the 'Current CMake targets' paragraph and extracts all
    backtick-quoted `duct_*` names from it.
    """
    text = claude_md.read_text(encoding='utf-8', errors='replace')

    # Find the paragraph that starts with **Current CMake targets**
    # It spans until the next blank line or heading.
    section_match = _TARGETS_SECTION_RE.search(text)
    if not section_match:
        return set(), False

    # Grab text from the section start to the next blank line or heading
    start = section_match.start()
    # Find end: next double-newline or end of file
    end_match = re.search(r'\n\s*\n', text[start:])
    if end_match:
        section_text = text[start: start + end_match.end()]
    else:
        section_text = text[start:]

    targets = set(_CLAUDE_TARGET_RE.findall(section_text))
    return targets, True


def check_ctest_count(claude_md: Path) -> List[str]:
    """Return a list of violation messages if CLAUDE.md contains hardcoded
    CTest count patterns."""
    text = claude_md.read_text(encoding='utf-8', errors='replace')
    violations = []
    for m in _CTEST_COUNT_RE.finditer(text):
        line_num = text[:m.start()].count('\n') + 1
        violations.append(
            f"  CLAUDE.md:{line_num}: hardcoded CTest count found: '{m.group()}'\n"
            f"    Fix: remove the count and point readers to `ctest -N` instead."
        )
    return violations


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(
        description="Check CLAUDE.md target list against actual CMake targets"
    )
    parser.add_argument(
        '--root', default=None,
        help='Project root directory (default: parent of tools/)'
    )
    args = parser.parse_args()

    if args.root:
        root = Path(args.root).resolve()
    else:
        root = Path(__file__).resolve().parent.parent

    if not root.is_dir():
        print(f"Error: root directory not found: {root}", file=sys.stderr)
        return 1

    claude_md = root / 'CLAUDE.md'
    if not claude_md.is_file():
        print(f"Error: CLAUDE.md not found at {claude_md}", file=sys.stderr)
        return 1

    print(f"Checking CLAUDE.md target freshness in: {root}")
    print()

    # --- Collect real targets ---
    real_targets = collect_cmake_targets(root)
    print(f"Found {len(real_targets)} production/tool CMake targets:")
    for t in sorted(real_targets):
        print(f"  {t}")
    print()

    # --- Collect documented targets ---
    doc_targets, section_found = collect_claude_targets(claude_md)
    if not section_found:
        print("ERROR: 'Current CMake targets' section not found in CLAUDE.md.")
        print("  Either add the section or remove the target list entirely and")
        print("  update this script accordingly.")
        return 1

    print(f"Found {len(doc_targets)} targets listed in CLAUDE.md:")
    for t in sorted(doc_targets):
        print(f"  {t}")
    print()

    # --- Diff ---
    missing_from_doc = real_targets - doc_targets
    stale_in_doc = doc_targets - real_targets

    violations: List[str] = []

    if missing_from_doc:
        violations.append(
            "CLAUDE.md is MISSING these real targets (add them):\n" +
            "".join(f"  + {t}\n" for t in sorted(missing_from_doc))
        )

    if stale_in_doc:
        violations.append(
            "CLAUDE.md lists these targets that NO LONGER EXIST (remove them):\n" +
            "".join(f"  - {t}\n" for t in sorted(stale_in_doc))
        )

    # --- CTest count check ---
    ctest_violations = check_ctest_count(claude_md)
    if ctest_violations:
        violations.append(
            "CLAUDE.md contains hardcoded CTest counts (must be removed):\n" +
            "\n".join(ctest_violations)
        )

    if violations:
        print("FOUND VIOLATIONS:\n")
        for v in violations:
            print(v)
        return 1

    print("CLAUDE.md target list is up to date. No violations found.")
    return 0


if __name__ == '__main__':
    sys.exit(main())
