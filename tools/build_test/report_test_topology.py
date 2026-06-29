#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import os
import re
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable


SCHEMA_VERSION = 1
SKIPPED_DIRS = {
    ".git",
    ".vs",
    ".vscode",
    "__pycache__",
    "build",
    "extern",
    "out",
    "vcpkg_installed",
}
ARG_KEYWORDS = {"SOURCES", "LIBS", "LABELS", "PROPERTIES", "COMMAND", "NAME"}
EXCLUDED_BUNDLE_LABELS = {
    "benchmark",
    "d3d12",
    "golden",
    "gpu",
    "integration",
    "vulkan",
    "window",
}


@dataclass(frozen=True)
class CMakeInvocation:
    name: str
    text: str
    path: Path
    line: int


@dataclass(frozen=True)
class TestTarget:
    target: str
    type: str
    category: str
    path: str
    directory: str
    sources: list[str]
    sourceCount: int
    libs: list[str]
    labels: list[str]


@dataclass(frozen=True)
class BundleCandidate:
    category: str
    directory: str
    targetCount: int
    sourceCount: int
    labels: list[str]
    targets: list[str]


def _repo_relative(root: Path, path: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def _iter_cmake_files(root: Path) -> Iterable[Path]:
    tests_root = root / "tests"
    if not tests_root.is_dir():
        return
    for directory, dir_names, file_names in os.walk(tests_root):
        dir_names[:] = [name for name in dir_names if name not in SKIPPED_DIRS]
        current_dir = Path(directory)
        for file_name in file_names:
            if file_name == "CMakeLists.txt" or file_name.endswith(".cmake"):
                yield current_dir / file_name


def _line_for_offset(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def _is_word_char(char: str) -> bool:
    return char.isalnum() or char == "_"


def _find_matching_paren(text: str, open_index: int) -> int | None:
    depth = 0
    in_quote = False
    in_comment = False
    index = open_index
    while index < len(text):
        char = text[index]
        if in_comment:
            if char == "\n":
                in_comment = False
            index += 1
            continue
        if char == "#" and not in_quote:
            in_comment = True
            index += 1
            continue
        if char == '"' and (index == 0 or text[index - 1] != "\\"):
            in_quote = not in_quote
            index += 1
            continue
        if in_quote:
            index += 1
            continue
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
            if depth == 0:
                return index
        index += 1
    return None


def _find_invocations(path: Path, names: set[str]) -> list[CMakeInvocation]:
    text = path.read_text(encoding="utf-8", errors="ignore")
    lower = text.lower()
    wanted = {name.lower(): name for name in names}
    invocations: list[CMakeInvocation] = []
    index = 0
    in_quote = False
    in_comment = False

    while index < len(text):
        char = text[index]
        if in_comment:
            if char == "\n":
                in_comment = False
            index += 1
            continue
        if char == "#" and not in_quote:
            in_comment = True
            index += 1
            continue
        if char == '"' and (index == 0 or text[index - 1] != "\\"):
            in_quote = not in_quote
            index += 1
            continue
        if in_quote:
            index += 1
            continue

        matched_name = None
        for lower_name, original_name in wanted.items():
            end = index + len(lower_name)
            if lower.startswith(lower_name, index):
                before_ok = index == 0 or not _is_word_char(text[index - 1])
                after_ok = end >= len(text) or not _is_word_char(text[end])
                if before_ok and after_ok:
                    matched_name = original_name
                    break
        if matched_name is None:
            index += 1
            continue

        open_index = index + len(matched_name)
        while open_index < len(text) and text[open_index].isspace():
            open_index += 1
        if open_index >= len(text) or text[open_index] != "(":
            index += 1
            continue

        close_index = _find_matching_paren(text, open_index)
        if close_index is None:
            index += 1
            continue

        invocations.append(
            CMakeInvocation(
                name=matched_name,
                text=text[index : close_index + 1],
                path=path,
                line=_line_for_offset(text, index),
            )
        )
        index = close_index + 1

    return invocations


def _strip_cmake_comments(text: str) -> str:
    result: list[str] = []
    in_quote = False
    index = 0
    while index < len(text):
        char = text[index]
        if char == '"' and (index == 0 or text[index - 1] != "\\"):
            in_quote = not in_quote
            result.append(char)
            index += 1
            continue
        if char == "#" and not in_quote:
            while index < len(text) and text[index] != "\n":
                index += 1
            continue
        result.append(char)
        index += 1
    return "".join(result)


def _body_tokens(invocation: CMakeInvocation) -> list[str]:
    open_index = invocation.text.find("(")
    close_index = invocation.text.rfind(")")
    if open_index == -1 or close_index == -1 or close_index <= open_index:
        return []
    body = _strip_cmake_comments(invocation.text[open_index + 1 : close_index])
    return [token.strip('"') for token in re.findall(r'"[^"]*"|\S+', body)]


def _collect_keyword_values(tokens: list[str], keyword: str) -> list[str]:
    values: list[str] = []
    collecting = False
    for token in tokens:
        upper = token.upper()
        if upper == keyword:
            collecting = True
            continue
        if collecting and upper in ARG_KEYWORDS:
            break
        if collecting:
            values.append(token)
    return values


def _split_labels(labels: Iterable[str]) -> list[str]:
    result: set[str] = set()
    for label_value in labels:
        for label in label_value.split(";"):
            stripped = label.strip()
            if stripped:
                result.add(stripped)
    return sorted(result)


def _category_for(path: str, target: str, labels: list[str]) -> str:
    label_set = set(labels)
    if "benchmark" in label_set or "/benchmark/" in path or target.startswith("duct_bench_"):
        return "benchmark"
    if "integration" in label_set or "/integration/" in path:
        return "integration"
    if "unit" in label_set or "/unit/" in path:
        return "unit"
    return "other"


def _manual_test_labels(invocations: list[CMakeInvocation]) -> dict[str, list[str]]:
    labels_by_target: dict[str, list[str]] = {}
    for invocation in invocations:
        if invocation.name != "set_tests_properties":
            continue
        tokens = _body_tokens(invocation)
        labels = _split_labels(_collect_keyword_values(tokens, "LABELS"))
        if not labels:
            continue
        targets: list[str] = []
        for token in tokens:
            if token.upper() == "PROPERTIES":
                break
            targets.append(token)
        for target in targets:
            labels_by_target[target] = labels
    return labels_by_target


def _parse_add_test_name(invocation: CMakeInvocation) -> str:
    tokens = _body_tokens(invocation)
    if not tokens:
        return ""
    if tokens[0].upper() == "NAME" and len(tokens) > 1:
        return tokens[1]
    return tokens[0]


def _parse_targets(root: Path) -> list[TestTarget]:
    targets: list[TestTarget] = []
    for cmake_file in _iter_cmake_files(root):
        relative_path = _repo_relative(root, cmake_file)
        relative_dir = _repo_relative(root, cmake_file.parent)
        invocations = _find_invocations(cmake_file, {"duct_add_gtest", "add_test", "set_tests_properties"})
        manual_labels = _manual_test_labels(invocations)

        for invocation in invocations:
            tokens = _body_tokens(invocation)
            if invocation.name == "duct_add_gtest":
                if not tokens:
                    continue
                target = tokens[0]
                sources = _collect_keyword_values(tokens, "SOURCES")
                libs = _collect_keyword_values(tokens, "LIBS")
                labels = _split_labels(_collect_keyword_values(tokens, "LABELS"))
                targets.append(
                    TestTarget(
                        target=target,
                        type="gtest",
                        category=_category_for(relative_path, target, labels),
                        path=relative_path,
                        directory=relative_dir,
                        sources=sources,
                        sourceCount=len(sources),
                        libs=libs,
                        labels=labels,
                    )
                )
            elif invocation.name == "add_test":
                target = _parse_add_test_name(invocation)
                if not target:
                    continue
                labels = manual_labels.get(target, [])
                targets.append(
                    TestTarget(
                        target=target,
                        type="ctest",
                        category=_category_for(relative_path, target, labels),
                        path=relative_path,
                        directory=relative_dir,
                        sources=[],
                        sourceCount=0,
                        libs=[],
                        labels=labels,
                    )
                )

    return sorted(targets, key=lambda item: (item.category, item.directory, item.target))


def _summarize(targets: list[TestTarget]) -> dict[str, object]:
    by_category = {"benchmark": 0, "integration": 0, "other": 0, "unit": 0}
    by_directory: dict[str, int] = {}
    for target in targets:
        by_category[target.category] = by_category.get(target.category, 0) + 1
        by_directory[target.directory] = by_directory.get(target.directory, 0) + 1

    return {
        "totalTargets": len(targets),
        "byCategory": by_category,
        "byDirectory": dict(sorted(by_directory.items())),
    }


def _bundle_candidates(targets: list[TestTarget], min_targets: int) -> list[BundleCandidate]:
    groups: dict[str, list[TestTarget]] = {}
    for target in targets:
        if target.category != "unit" or target.type != "gtest":
            continue
        groups.setdefault(target.directory, []).append(target)

    candidates: list[BundleCandidate] = []
    for directory, group_targets in sorted(groups.items()):
        if len(group_targets) < min_targets:
            continue
        label_set = sorted({label for target in group_targets for label in target.labels})
        if set(label_set) & EXCLUDED_BUNDLE_LABELS:
            continue
        candidates.append(
            BundleCandidate(
                category="unit",
                directory=directory,
                targetCount=len(group_targets),
                sourceCount=sum(target.sourceCount for target in group_targets),
                labels=label_set,
                targets=sorted(target.target for target in group_targets),
            )
        )
    return candidates


def _build_report(root: Path, min_bundle_targets: int) -> dict[str, object]:
    targets = _parse_targets(root)
    return {
        "schemaVersion": SCHEMA_VERSION,
        "root": str(root),
        "summary": _summarize(targets),
        "bundleCandidates": [asdict(candidate) for candidate in _bundle_candidates(targets, min_bundle_targets)],
        "targets": [asdict(target) for target in targets],
    }


def _print_text(report: dict[str, object]) -> None:
    summary = report["summary"]
    if not isinstance(summary, dict):
        return
    print("test topology report")
    print(f"root: {report['root']}")
    print(f"targets: {summary['totalTargets']}")
    print("by category:")
    by_category = summary["byCategory"]
    if isinstance(by_category, dict):
        for category, count in by_category.items():
            print(f"  {category}: {count}")
    print("bundle candidates:")
    candidates = report["bundleCandidates"]
    if isinstance(candidates, list):
        for candidate in candidates:
            if isinstance(candidate, dict):
                print(
                    "  {directory}: {targetCount} targets, {sourceCount} sources, labels={labels}".format(
                        **candidate
                    )
                )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Report Duct CTest/GoogleTest target topology")
    parser.add_argument("--root", default=".", help="repository root to inspect")
    parser.add_argument("--format", choices=("text", "json"), default="text")
    parser.add_argument(
        "--min-bundle-targets",
        type=int,
        default=4,
        help="minimum gtest target count before a unit directory is reported as a bundle candidate",
    )
    args = parser.parse_args(argv)

    root = Path(args.root).resolve()
    report = _build_report(root, args.min_bundle_targets)
    if args.format == "json":
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        _print_text(report)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
