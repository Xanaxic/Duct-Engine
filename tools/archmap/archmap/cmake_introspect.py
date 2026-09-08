from __future__ import annotations

import os
import re
from collections import defaultdict
from pathlib import Path

TARGET_LINK_RE = re.compile(r"target_link_libraries\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s+([^)]*)\)", re.IGNORECASE | re.MULTILINE)
TARGET_DECL_RE = re.compile(
    r"\badd_(?:library|executable|custom_target)\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)",
    re.IGNORECASE | re.MULTILINE,
)
SCOPE_WORDS = {"PUBLIC", "PRIVATE", "INTERFACE", "debug", "optimized", "general"}
EXCLUDED_DIR_NAMES = {
    ".git",
    ".pytest-managed",
    ".pytest_cache",
    "build",
    "out",
    "install",
    "vcpkg_installed",
}
ARCHMAP_FIXTURE_MARKER = ("tools", "archmap", "tests", "fixtures")


def _strip_comments(text: str) -> str:
    lines = []
    for line in text.splitlines():
        lines.append(line.split("#", 1)[0])
    return "\n".join(lines)


def _contains_sequence(parts: tuple[str, ...], marker: tuple[str, ...]) -> bool:
    return any(parts[index : index + len(marker)] == marker for index in range(len(parts) - len(marker) + 1))


def _iter_cmake_files(cmake_root: Path):
    resolved_root = cmake_root.resolve()
    root_parts = tuple(part.lower() for part in resolved_root.parts)
    root_is_archmap_fixture = _contains_sequence(root_parts, ARCHMAP_FIXTURE_MARKER)
    cmake_files: list[Path] = []
    for directory, child_dirs, files in os.walk(resolved_root):
        # Prune before descent: filtering rglob results still visits every build/cache file.
        child_dirs[:] = [name for name in child_dirs if name.lower() not in EXCLUDED_DIR_NAMES]
        current = Path(directory)
        if not root_is_archmap_fixture and _contains_sequence(
            tuple(part.lower() for part in current.parts), ARCHMAP_FIXTURE_MARKER
        ):
            child_dirs.clear()
            continue
        if "CMakeLists.txt" in files:
            cmake_files.append(current / "CMakeLists.txt")
    yield from sorted(cmake_files)



def parse_target_links(cmake_root: Path, known_targets: set[str] | None = None) -> dict[str, set[str]]:
    links: dict[str, set[str]] = defaultdict(set)
    if not cmake_root.exists():
        return {}
    for cmake_file in _iter_cmake_files(cmake_root):
        text = _strip_comments(cmake_file.read_text(encoding="utf-8", errors="ignore"))
        for match in TARGET_LINK_RE.finditer(text):
            target = match.group(1)
            body = re.sub(r"\s+", " ", match.group(2)).strip()
            tokens = [token for token in body.split(" ") if token and token not in SCOPE_WORDS]
            for token in tokens:
                dep = token.strip()
                if "::" in dep or dep.startswith("$"):
                    continue
                if known_targets is not None and dep not in known_targets:
                    continue
                if known_targets is None and not dep.startswith("duct_"):
                    continue
                links[target].add(dep)
    return dict(links)


def parse_declared_targets(cmake_root: Path) -> set[str]:
    targets: set[str] = set()
    if not cmake_root.exists():
        return targets
    for cmake_file in _iter_cmake_files(cmake_root):
        text = _strip_comments(cmake_file.read_text(encoding="utf-8", errors="ignore"))
        targets.update(match.group(1) for match in TARGET_DECL_RE.finditer(text))
    return targets
