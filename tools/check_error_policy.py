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
COPY_PROPAGATION_CALLS = ("Err", "PropagateError")
CONTEXT_CALLS = ("PropagateError", "WithContext")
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


def sanitize_cpp(source: str) -> str:
    """Replace comments and literals with spaces while preserving offsets and newlines."""
    output = list(source)
    index = 0
    state = "code"
    quote = ""
    while index < len(source):
        current = source[index]
        following = source[index + 1] if index + 1 < len(source) else ""
        if state == "code":
            if current == "/" and following == "/":
                output[index] = output[index + 1] = " "
                index += 2
                state = "line_comment"
                continue
            if current == "/" and following == "*":
                output[index] = output[index + 1] = " "
                index += 2
                state = "block_comment"
                continue
            if current in ('"', "'"):
                quote = current
                output[index] = " "
                index += 1
                state = "literal"
                continue
        elif state == "line_comment":
            if current == "\n":
                state = "code"
            else:
                output[index] = " "
            index += 1
            continue
        elif state == "block_comment":
            if current == "*" and following == "/":
                output[index] = output[index + 1] = " "
                index += 2
                state = "code"
                continue
            if current != "\n":
                output[index] = " "
            index += 1
            continue
        elif state == "literal":
            if current == "\\":
                output[index] = " "
                if index + 1 < len(source):
                    if source[index + 1] != "\n":
                        output[index + 1] = " "
                    index += 2
                    continue
            if current == quote:
                output[index] = " "
                index += 1
                state = "code"
                continue
            if current != "\n":
                output[index] = " "
            index += 1
            continue
        index += 1
    return "".join(output)


def line_number(source: str, offset: int) -> int:
    return source.count("\n", 0, offset) + 1


def matching_close_parenthesis(code: str, opening: int) -> int | None:
    depth = 0
    for index in range(opening, len(code)):
        if code[index] == "(":
            depth += 1
        elif code[index] == ")":
            depth -= 1
            if depth == 0:
                return index
    return None


def enclosing_open_parentheses(code: str, offset: int) -> list[int]:
    stack = []
    for index, character in enumerate(code[:offset]):
        if character == "(":
            stack.append(index)
        elif character == ")" and stack:
            stack.pop()
    return stack


def call_name_before(code: str, opening: int) -> str | None:
    match = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*$", code[:opening])
    return match.group(1) if match is not None else None


def top_level_argument_spans(code: str, opening: int, closing: int) -> list[tuple[int, int]]:
    spans = []
    argument_start = opening + 1
    depth = 0
    for index in range(argument_start, closing):
        if code[index] in "([{":
            depth += 1
        elif code[index] in ")]}":
            depth -= 1
        elif code[index] == "," and depth == 0:
            spans.append((argument_start, index))
            argument_start = index + 1
    spans.append((argument_start, closing))
    return spans


def policy_violations(relative_path: Path, source: str) -> list[Violation]:
    violations = []
    code = sanitize_cpp(source)

    for match in re.finditer(r"\.\s*GetError\s*\(\s*\)", code):
        enclosing_calls = (
            call_name_before(code, opening)
            for opening in reversed(enclosing_open_parentheses(code, match.start()))
        )
        if any(name in COPY_PROPAGATION_CALLS for name in enclosing_calls):
            violations.append(
                Violation(
                    path=relative_path,
                    line=line_number(source, match.start()),
                    message="error propagation must use std::move(result).TakeError()",
                )
            )

    string_literal = re.compile(
        r'(?:u8|u|U|L)?"(?P<body>(?:\\.|[^"\\])*)"'
    )
    call_pattern = re.compile(r"\b(?P<name>PropagateError|WithContext|DUCT_TRY_ASSIGN|DUCT_TRY)\s*\(")
    for match in call_pattern.finditer(code):
        opening = code.find("(", match.start())
        closing = matching_close_parenthesis(code, opening)
        if closing is None:
            continue
        arguments = top_level_argument_spans(code, opening, closing)
        context_index = {"WithContext": 0, "PropagateError": 1,
                         "DUCT_TRY": 1, "DUCT_TRY_ASSIGN": 2}[match.group("name")]
        if context_index >= len(arguments):
            continue
        context_start, context_end = arguments[context_index]
        for literal in string_literal.finditer(source, context_start, context_end):
            if not literal.group("body").rstrip().endswith(":"):
                continue
            violations.append(
                Violation(
                    path=relative_path,
                    line=line_number(source, literal.start()),
                    message="structured error context must not end with a colon",
                )
            )

    control_suffix = re.compile(
        r"(?:\bif\s*\([^;{}]*\)|\bfor\s*\([^;{}]*\)|"
        r"\bwhile\s*\([^;{}]*\)|\belse)\s*$",
        re.DOTALL,
    )
    for match in re.finditer(r"\bDUCT_TRY_ASSIGN\s*\(", code):
        if code[max(0, match.start() - 80) : match.start()].lstrip().startswith("#define"):
            continue
        prefix = code[max(0, match.start() - 1000) : match.start()]
        boundary = max(prefix.rfind(";"), prefix.rfind("}"), prefix.rfind("{"))
        if control_suffix.search(prefix[boundary + 1 :]):
            violations.append(
                Violation(
                    path=relative_path,
                    line=line_number(source, match.start()),
                    message="DUCT_TRY_ASSIGN must be used inside a braced control-flow body",
                )
            )

    return violations


def check_root(root: Path) -> list[Violation]:
    root = root.resolve()
    violations = []
    for path in iter_production_sources(root):
        relative_path = path.relative_to(root)
        source = path.read_text(encoding="utf-8")
        for source_line_number, line in enumerate(source.splitlines(), start=1):
            for token in FORBIDDEN_TOKENS:
                if token in line and not is_allowed(relative_path, token, line):
                    violations.append(
                        Violation(
                            path=relative_path,
                            line=source_line_number,
                            message=f"production source uses forbidden {token}",
                        )
                    )
        violations.extend(policy_violations(relative_path, source))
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
