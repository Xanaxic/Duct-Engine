#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import os
import re
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable


SCHEMA_VERSION = 1
SKIPPED_DIRS = {
    ".git",
    ".pytest-managed",
    ".pytest_cache",
    ".vs",
    ".vscode",
    "__pycache__",
    "build",
    "extern",
    "out",
    "vcpkg_installed",
}
SOURCE_DIR_MARKERS = (
    "${CMAKE_CURRENT_SOURCE_DIR}",
    "${CMAKE_SOURCE_DIR}",
    "${PROJECT_SOURCE_DIR}",
)
GENERATED_PATH_RE = re.compile(r"(^|/)(generated|autogen)(/|$)|\.generated\.", re.IGNORECASE)
DOC_TARGET_RE = re.compile(r"`(duct_[A-Za-z0-9_]+)`")
STARTUP_PRESENTATION_TARGET = "duct_startup_presentation"
STARTUP_PRESENTATION_PRODUCT_OWNER = "duct_editor_app"
LINK_SCOPE_KEYWORDS = {"PUBLIC", "PRIVATE", "INTERFACE", "LINK_PUBLIC", "LINK_PRIVATE"}
LINK_ITEM_QUALIFIERS = {"DEBUG", "OPTIMIZED", "GENERAL"}
STARTUP_NATIVE_LIBRARIES = {"d2d1", "dwrite", "windowscodecs"}
STARTUP_PRESENTATION_ALLOWED_LINK_ITEMS = {
    "duct_core",
    "d2d1",
    "dwrite",
    "ole32",
    "user32",
    "windowscodecs",
}


@dataclass(frozen=True)
class Finding:
    code: str
    severity: str
    path: str
    line: int
    message: str
    target: str | None = None


@dataclass(frozen=True)
class CMakeInvocation:
    name: str
    text: str
    path: Path
    line: int


def _repo_relative(root: Path, path: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def _iter_files(root: Path, names: set[str] | None = None, suffixes: tuple[str, ...] = ()) -> Iterable[Path]:
    for directory, dir_names, file_names in os.walk(root):
        dir_names[:] = [name for name in dir_names if name not in SKIPPED_DIRS]
        current_dir = Path(directory)
        for file_name in file_names:
            path = current_dir / file_name
            if names is not None and path.name in names:
                yield path
            elif suffixes and path.suffix in suffixes:
                yield path


def _iter_doc_files(root: Path) -> Iterable[Path]:
    docs_root = root / "docs" / "plans"
    if not docs_root.is_dir():
        return
    for directory, dir_names, file_names in os.walk(docs_root):
        dir_names[:] = [name for name in dir_names if name not in SKIPPED_DIRS]
        current_dir = Path(directory)
        for file_name in file_names:
            path = current_dir / file_name
            if path.suffix == ".md":
                yield path


def _iter_cmake_files(root: Path) -> Iterable[Path]:
    yield from _iter_files(root, names={"CMakeLists.txt"}, suffixes=(".cmake",))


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


def _line_for_offset(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def _is_word_char(char: str) -> bool:
    return char.isalnum() or char == "_"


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


def _keyword_present(invocation: CMakeInvocation, keyword: str) -> bool:
    return re.search(rf"(?<![A-Za-z0-9_]){re.escape(keyword)}(?![A-Za-z0-9_])", invocation.text, re.IGNORECASE) is not None


def _body_tokens(invocation: CMakeInvocation) -> list[str]:
    open_index = invocation.text.find("(")
    close_index = invocation.text.rfind(")")
    if open_index == -1 or close_index == -1 or close_index <= open_index:
        return []
    body = _strip_cmake_comments(invocation.text[open_index + 1 : close_index])
    return re.findall(r'"[^"]*"|\S+', body)


def _first_argument(invocation: CMakeInvocation) -> str:
    tokens = _body_tokens(invocation)
    if not tokens:
        return ""
    return tokens[0].strip('"')


def _custom_command_touches_source_tree(invocation: CMakeInvocation) -> bool:
    text = invocation.text
    if not any(marker in text for marker in SOURCE_DIR_MARKERS):
        return False
    lower = text.lower()
    if "generated" in lower or "autogen" in lower:
        return True
    source_marker_re = "|".join(re.escape(marker.lower()) for marker in SOURCE_DIR_MARKERS)
    return re.search(rf"(--out|--output|output|byproducts)\s+[^\r\n)]*({source_marker_re})", lower) is not None


def _audit_custom_commands(root: Path) -> list[Finding]:
    findings: list[Finding] = []
    for cmake_file in _iter_cmake_files(root):
        for invocation in _find_invocations(cmake_file, {"add_custom_command"}):
            has_target_form = _keyword_present(invocation, "TARGET")
            has_anchor = _keyword_present(invocation, "OUTPUT") or _keyword_present(invocation, "BYPRODUCTS")
            if not has_target_form and not has_anchor:
                findings.append(
                    Finding(
                        code="custom-command-missing-output-anchor",
                        severity="error",
                        path=_repo_relative(root, cmake_file),
                        line=invocation.line,
                        message="add_custom_command without TARGET form must declare OUTPUT or BYPRODUCTS.",
                    )
                )
            if _custom_command_touches_source_tree(invocation):
                findings.append(
                    Finding(
                        code="custom-command-touches-source-tree",
                        severity="error",
                        path=_repo_relative(root, cmake_file),
                        line=invocation.line,
                        message="custom command appears to write generated output into the source tree.",
                    )
                )
    return findings


def _audit_test_labels(root: Path) -> list[Finding]:
    findings: list[Finding] = []
    for cmake_file in _iter_cmake_files(root):
        invocations = _find_invocations(
            cmake_file,
            {"duct_add_gtest", "duct_add_runtime_test", "add_test", "set_tests_properties"},
        )
        labeled_tests = _tests_with_set_properties_labels(invocations)

        for invocation in invocations:
            if invocation.name == "duct_add_gtest" and not _keyword_present(invocation, "LABELS"):
                target = _first_argument(invocation)
                findings.append(
                    Finding(
                        code="gtest-target-missing-labels",
                        severity="error",
                        path=_repo_relative(root, cmake_file),
                        line=invocation.line,
                        target=target or None,
                        message=f"duct_add_gtest target '{target}' is missing LABELS.",
                    )
                )
            elif invocation.name == "duct_add_runtime_test":
                target = _runtime_test_name(invocation)
                if target and not _is_cmake_template_name(target) and target not in labeled_tests:
                    findings.append(
                        Finding(
                            code="ctest-target-missing-labels",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=target,
                            message=f"duct_add_runtime_test target '{target}' has no LABELS in set_tests_properties.",
                        )
                    )
            elif invocation.name == "add_test":
                target = _add_test_name(invocation)
                if target and not _is_cmake_template_name(target) and target not in labeled_tests:
                    findings.append(
                        Finding(
                            code="ctest-target-missing-labels",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=target,
                            message=f"add_test target '{target}' has no LABELS in set_tests_properties.",
                        )
                    )

    return findings


def _is_cmake_template_name(name: str) -> bool:
    return "$" in name or "{" in name or "}" in name


def _add_test_name(invocation: CMakeInvocation) -> str:
    tokens = [token.strip('"') for token in _body_tokens(invocation)]
    if not tokens:
        return ""
    if tokens[0].upper() == "NAME" and len(tokens) > 1:
        return tokens[1]
    return tokens[0]


def _runtime_test_name(invocation: CMakeInvocation) -> str:
    tokens = [token.strip('"') for token in _body_tokens(invocation)]
    if len(tokens) < 2:
        return ""
    return tokens[1]


def _tests_with_set_properties_labels(invocations: list[CMakeInvocation]) -> set[str]:
    labels: set[str] = set()
    for invocation in invocations:
        if invocation.name != "set_tests_properties" or not _keyword_present(invocation, "LABELS"):
            continue
        tokens = [token.strip('"') for token in _body_tokens(invocation)]
        for token in tokens:
            if token.upper() == "PROPERTIES":
                break
            labels.add(token)
    return labels


def _target_link_entries(invocation: CMakeInvocation) -> list[tuple[str, str]]:
    tokens = _body_tokens(invocation)
    if len(tokens) < 2:
        return []

    visibility = "UNSCOPED"
    entries: list[tuple[str, str]] = []
    for raw_token in tokens[1:]:
        for token in raw_token.strip('"').split(";"):
            if not token:
                continue
            upper = token.upper()
            if upper in LINK_SCOPE_KEYWORDS:
                visibility = upper
                continue
            if upper in LINK_ITEM_QUALIFIERS:
                continue
            entries.append((token, visibility))
    return entries


def _link_item_references_target(item: str, target: str) -> bool:
    return (
        re.search(
            rf"(?<![A-Za-z0-9_]){re.escape(target)}(?![A-Za-z0-9_])",
            item,
        )
        is not None
    )


def _is_unit_test_cmake(root: Path, path: Path) -> bool:
    relative = _repo_relative(root, path)
    return relative == "tests/unit/CMakeLists.txt" or relative.startswith("tests/unit/")


def _declared_lab_targets(root: Path) -> set[str]:
    targets: set[str] = set()
    for cmake_file in _iter_cmake_files(root):
        if not _repo_relative(root, cmake_file).startswith("labs/"):
            continue
        invocations = _find_invocations(
            cmake_file,
            {"add_executable", "add_library", "add_custom_target"},
        )
        for invocation in invocations:
            name = _first_argument(invocation)
            if name and not _is_cmake_template_name(name):
                targets.add(name)
    return targets


def _audit_dependency_boundaries(root: Path) -> list[Finding]:
    findings: list[Finding] = []
    lab_targets = _declared_lab_targets(root)
    for cmake_file in _iter_cmake_files(root):
        consumer_is_lab = _repo_relative(root, cmake_file).startswith("labs/")
        for invocation in _find_invocations(cmake_file, {"target_link_libraries"}):
            consumer = _first_argument(invocation)
            entries = _target_link_entries(invocation)
            if consumer == STARTUP_PRESENTATION_TARGET:
                forbidden_dependencies = sorted(
                    item
                    for item, _visibility in entries
                    if item.lower().removesuffix(".lib")
                    not in STARTUP_PRESENTATION_ALLOWED_LINK_ITEMS
                )
                if forbidden_dependencies:
                    findings.append(
                        Finding(
                            code="startup-presentation-dependency-not-allowed",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=consumer,
                            message=(
                                "duct_startup_presentation may link only duct_core and its "
                                "reviewed Win32 compositor libraries; rejected: "
                                + ", ".join(forbidden_dependencies)
                                + "."
                            ),
                        )
                    )

            startup_entries = [
                (item, visibility)
                for item, visibility in entries
                if _link_item_references_target(item, STARTUP_PRESENTATION_TARGET)
            ]
            if startup_entries:
                allowed_consumer = consumer == STARTUP_PRESENTATION_PRODUCT_OWNER
                allowed_unit_test = _is_unit_test_cmake(root, cmake_file)
                if not allowed_consumer and not allowed_unit_test:
                    findings.append(
                        Finding(
                            code="startup-presentation-consumer-not-allowed",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=consumer or None,
                            message=(
                                "Only duct_editor_app and targets declared under tests/unit may "
                                "link duct_startup_presentation."
                            ),
                        )
                    )
                elif allowed_consumer and any(
                    visibility != "PRIVATE" for _item, visibility in startup_entries
                ):
                    findings.append(
                        Finding(
                            code="startup-presentation-product-link-not-private",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=consumer,
                            message=(
                                "duct_editor_app must link duct_startup_presentation PRIVATE so "
                                "the native capability does not leak through the product API."
                            ),
                        )
                    )

            if consumer == "duct_platform":
                leaked_libraries = sorted(
                    library
                    for library in STARTUP_NATIVE_LIBRARIES
                    if any(library in item.lower() for item, _visibility in entries)
                )
                if leaked_libraries:
                    findings.append(
                        Finding(
                            code="platform-startup-native-library-leak",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=consumer,
                            message=(
                                "duct_platform must not link startup compositor libraries: "
                                + ", ".join(leaked_libraries)
                                + "."
                            ),
                        )
                    )

            if not consumer_is_lab:
                lab_dependencies = sorted(
                    {
                        item
                        for item, _visibility in entries
                        if "labs/" in item
                        or any(
                            _link_item_references_target(item, lab_target)
                            for lab_target in lab_targets
                        )
                    }
                )
                if lab_dependencies:
                    findings.append(
                        Finding(
                            code="labs-target-consumer-not-allowed",
                            severity="error",
                            path=_repo_relative(root, cmake_file),
                            line=invocation.line,
                            target=consumer or None,
                            message=(
                                "production targets must not link labs/ targets; rejected: "
                                + ", ".join(lab_dependencies)
                                + "."
                            ),
                        )
                    )
    return findings


def _read_file_api_targets(build_dir: Path) -> set[str] | None:
    reply_dir = build_dir / ".cmake" / "api" / "v1" / "reply"
    if not reply_dir.is_dir():
        return None

    index_files = sorted(reply_dir.glob("index-*.json"), key=lambda path: path.stat().st_mtime, reverse=True)
    if not index_files:
        return None

    try:
        index_data = json.loads(index_files[0].read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return None

    reply = index_data.get("reply")
    if not isinstance(reply, dict):
        return None

    targets: set[str] = set()
    for key, value in reply.items():
        if not isinstance(value, dict) or value.get("kind") != "target":
            continue
        json_file = value.get("jsonFile") or key
        if not isinstance(json_file, str):
            continue
        target_path = reply_dir / json_file
        if not target_path.is_file():
            continue
        try:
            target_data = json.loads(target_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            continue
        name = target_data.get("name")
        if isinstance(name, str):
            targets.add(name)

    return targets


def _audit_doc_targets(root: Path, build_dir: Path | None) -> tuple[list[Finding], str]:
    if build_dir is None:
        return [], "skipped-no-build-dir"

    known_targets = _read_file_api_targets(build_dir)
    if known_targets is None:
        return [], "skipped-no-file-api"

    findings: list[Finding] = []
    for doc in sorted(_iter_doc_files(root)):
        text = doc.read_text(encoding="utf-8", errors="ignore")
        for match in DOC_TARGET_RE.finditer(text):
            target = match.group(1)
            if target in known_targets:
                continue
            findings.append(
                Finding(
                    code="doc-target-reference-missing",
                    severity="error",
                    path=_repo_relative(root, doc),
                    line=_line_for_offset(text, match.start()),
                    target=target,
                    message=f"docs/plans references target '{target}', but it is absent from CMake File API targets.",
                )
            )
    return findings, "checked"


def _generator_supports_check(root: Path, text: str) -> bool:
    generator_match = re.search(r"Generated by ([^.\r\n]+\.py)", text)
    if generator_match is None:
        return False
    generator_path = root / Path(generator_match.group(1).strip())
    if not generator_path.is_file():
        return False
    generator_text = generator_path.read_text(encoding="utf-8", errors="ignore")
    return "--check" in generator_text or "--generated" in generator_text


def _audit_source_generated_files(root: Path) -> list[Finding]:
    findings: list[Finding] = []
    for path in _iter_files(root, suffixes=(".h", ".hpp", ".cpp", ".c", ".md", ".json", ".png")):
        relative = _repo_relative(root, path)
        if not GENERATED_PATH_RE.search(relative):
            continue
        if path.suffix == ".png":
            continue
        text = path.read_text(encoding="utf-8", errors="ignore")[:4096]
        if "Generated by" in text and _generator_supports_check(root, text):
            continue
        findings.append(
            Finding(
                code="source-generated-file-unchecked",
                severity="warning",
                path=relative,
                line=1,
                message="generated-looking source file has no detected generator check path.",
            )
        )
    return findings


def _resolve_path(path: str) -> Path:
    return Path(path).resolve()


def _build_report(root: Path, build_dir: Path | None) -> dict[str, object]:
    doc_findings, doc_target_audit = _audit_doc_targets(root, build_dir)
    findings = [
        *_audit_custom_commands(root),
        *_audit_test_labels(root),
        *_audit_dependency_boundaries(root),
        *doc_findings,
        *_audit_source_generated_files(root),
    ]
    findings = sorted(findings, key=lambda finding: (finding.severity, finding.path, finding.line, finding.code))
    error_count = sum(1 for finding in findings if finding.severity == "error")
    warning_count = sum(1 for finding in findings if finding.severity == "warning")
    cmake_files_scanned = sum(1 for _ in _iter_cmake_files(root))
    return {
        "schemaVersion": SCHEMA_VERSION,
        "status": "failed" if error_count else "passed",
        "root": str(root),
        "buildDir": str(build_dir) if build_dir is not None else None,
        "cmakeFilesScanned": cmake_files_scanned,
        "docTargetAudit": doc_target_audit,
        "errorCount": error_count,
        "warningCount": warning_count,
        "findings": [asdict(finding) for finding in findings],
    }


def _print_text(report: dict[str, object]) -> None:
    print(f"audit_build_graph: {report['status']}")
    print(f"root: {report['root']}")
    print(f"cmake files scanned: {report['cmakeFilesScanned']}")
    print(f"doc-target audit: {report['docTargetAudit']}")
    print(f"errors: {report['errorCount']} warnings: {report['warningCount']}")
    findings = report["findings"]
    if not isinstance(findings, list):
        return
    for finding in findings:
        if not isinstance(finding, dict):
            continue
        location = f"{finding['path']}:{finding['line']}"
        target = f" target={finding['target']}" if finding.get("target") else ""
        print(f"{finding['severity']} {finding['code']} {location}{target}: {finding['message']}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Audit Duct build graph guardrails")
    parser.add_argument("--root", default=".", help="repository root to audit")
    parser.add_argument("--build-dir", default=None, help="optional configured build directory")
    parser.add_argument("--format", choices=("text", "json"), default="text")
    parser.add_argument(
        "--allow-empty",
        action="store_true",
        help="accept a scan that finds no CMake files",
    )
    args = parser.parse_args(argv)

    root = _resolve_path(args.root)
    if not root.is_dir():
        print(f"audit_build_graph: error: root directory not found: {root}", file=sys.stderr)
        return 2

    build_dir = _resolve_path(args.build_dir) if args.build_dir else None
    try:
        report = _build_report(root, build_dir)
    except OSError as exc:
        print(
            f"audit_build_graph: error: could not read build graph inputs: {exc}",
            file=sys.stderr,
        )
        return 2

    if args.format == "json":
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        _print_text(report)

    if report["cmakeFilesScanned"] == 0 and not args.allow_empty:
        print(
            f"audit_build_graph: scanned 0 CMake files under {root}; "
            "pass --allow-empty to accept an empty scan.",
            file=sys.stderr,
        )
        return 2
    return 1 if report["status"] == "failed" else 0


if __name__ == "__main__":
    raise SystemExit(main())
