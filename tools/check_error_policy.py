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


_HEX_DIGITS = frozenset("0123456789abcdefABCDEF")
_RAW_STRING_PREFIXES = ("u8R", "uR", "UR", "LR", "R")
_CHAR_ENCODING_PREFIXES = ("u8", "u", "U", "L")


def _is_ident_continue(char: str) -> bool:
    return char.isalnum() or char == "_"


def _token_prefix_before(source: str, index: int, token: str) -> bool:
    start = index - len(token)
    if start < 0 or source[start:index] != token:
        return False
    return start == 0 or not _is_ident_continue(source[start - 1])


def _is_char_encoding_prefix(source: str, quote_index: int) -> bool:
    return any(
        _token_prefix_before(source, quote_index, token) for token in _CHAR_ENCODING_PREFIXES
    )


def _in_prefixed_number(source: str, quote_index: int) -> bool:
    index = quote_index
    while index > 0:
        index -= 1
        char = source[index]
        if char in "xXbB" and index > 0 and source[index - 1] == "0":
            before = index - 2
            if before < 0 or not _is_ident_continue(source[before]):
                return True
        if char == "'" or char.isdigit() or char in "abcdefABCDEF":
            continue
        return False
    return False


def _is_digit_separator(source: str, index: int) -> bool:
    if index == 0 or index + 1 >= len(source):
        return False
    previous = source[index - 1]
    following = source[index + 1]
    if previous.isdigit() and following.isdigit():
        return True
    if previous not in _HEX_DIGITS or following not in _HEX_DIGITS:
        return False
    if _is_char_encoding_prefix(source, index):
        return False
    return _in_prefixed_number(source, index)


def _raw_string_close_index(source: str, quote_index: int) -> int | None:
    if not any(
        _token_prefix_before(source, quote_index, token) for token in _RAW_STRING_PREFIXES
    ):
        return None
    open_paren = source.find("(", quote_index + 1)
    if open_paren < 0:
        return None
    delimiter = source[quote_index + 1 : open_paren]
    if any(char in "()\\\n\r\t " for char in delimiter):
        return None
    closer = ")" + delimiter + '"'
    found = source.find(closer, open_paren + 1)
    if found < 0:
        return None
    return found + len(closer) - 1


def _blank_except_newlines(output: list[str], source: str, start: int, end: int) -> None:
    for index in range(start, end):
        if source[index] != "\n":
            output[index] = " "


def sanitize_cpp(source: str) -> str:
    """Replace comments and literals with spaces while preserving offsets and newlines.

    Digit separators such as 1'000 and 0xFFFF'FFFF stay in code. This is a scanner
    for the error-policy gate, not a C++ parser.
    """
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
            if current == "'":
                if _is_digit_separator(source, index):
                    index += 1
                    continue
                quote = current
                output[index] = " "
                index += 1
                state = "literal"
                continue
            if current == '"':
                raw_close = _raw_string_close_index(source, index)
                if raw_close is not None:
                    _blank_except_newlines(output, source, index, raw_close + 1)
                    index = raw_close + 1
                    continue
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


def check_root(root: Path, *, sources: list[Path] | None = None) -> list[Violation]:
    root = root.resolve()
    violations = []
    if sources is None:
        sources = list(iter_production_sources(root))
    for path in sources:
        relative_path = path.relative_to(root)
        try:
            source = path.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError) as exc:
            violations.append(
                Violation(
                    path=relative_path,
                    line=0,
                    message=f"could not read file: {exc}",
                )
            )
            continue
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
    parser.add_argument(
        "--allow-empty",
        action="store_true",
        help="accept a scan that finds no production source files",
    )
    args = parser.parse_args()

    root = args.root.resolve()
    if not root.is_dir():
        print(f"Error: root directory not found: {root}", file=sys.stderr)
        return 1

    try:
        sources = list(iter_production_sources(root))
    except OSError as exc:
        print(f"Error policy check failed: could not scan {root}: {exc}", file=sys.stderr)
        return 1

    print(f"Error policy: scanned {len(sources)} production source file(s) under {root}")
    if not sources and not args.allow_empty:
        print(
            "Error policy check failed: no production source files scanned; "
            "pass --allow-empty to accept an empty scan.",
            file=sys.stderr,
        )
        return 1

    violations = check_root(root, sources=sources)
    if violations:
        print("Error policy violations:")
        for violation in violations:
            print(f"  {violation.path}:{violation.line}: {violation.message}")
        return 1

    print("Error policy check passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
