#!/usr/bin/env python3
"""Migrate exact Result A/B/C shapes to DUCT_TRY / DUCT_TRY_ASSIGN."""

from __future__ import annotations

import argparse
import difflib
import re
import shutil
import subprocess
import sys
import time
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

MACROS_INC = '#include "engine/core/error/result_macros.h"'
RESULT_INC = '#include "engine/core/error/result.h"'
SKIP_DIRS = {"tests", "labs", "extern", "build", "generated", "__pycache__", ".git"}
SKIP_REASONS = (
    "r_used_elsewhere",
    "comment_or_directive",
    "too_long",
    "missing_include",
    "other_shape",
)
CODE, COMMENT, STRING, PREPROC = 0, 1, 2, 3
IDENT_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
AUTO_RE = re.compile(r"(?m)^([ \t]*)auto[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[ \t]*")
CALL_HEAD_RE = re.compile(
    r"(?:[A-Za-z_][A-Za-z0-9_]*\s*(?:\.|->|::)\s*)*[A-Za-z_][A-Za-z0-9_]*\s*\("
)
USING_RE = re.compile(r"using\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*")
INCLUDE_RE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+"([^"]+)"')
DIRECTIVE_RE = re.compile(r"^[ \t]*#[ \t]*([A-Za-z]+)")
MODULE_RE = re.compile(r"^[ \t]*(?:export[ \t]+)?(?:module|import)\b")
IF_DIRECTIVES = frozenset({"if", "ifdef", "ifndef"})
ISERR_RE = re.compile(r"\.IsErr\s*\(")


@dataclass
class Hit:
    shape: str
    start: int
    end: int
    replacement: str
    original: str
    line: int


@dataclass
class Outcome:
    text: str
    hits: list[Hit] = field(default_factory=list)
    skips: Counter = field(default_factory=Counter)
    file_error: str | None = None
    include_skip: str | None = None


def which_clang_format() -> str | None:
    return shutil.which("clang-format")


def is_raw_string(src: str, i: int) -> bool:
    for pref in ("u8R", "LR", "uR", "UR", "R"):
        p = i - len(pref)
        if p < 0 or src[p:i] != pref:
            continue
        if p > 0 and (src[p - 1].isalnum() or src[p - 1] == "_"):
            continue
        return True
    return False


def lex(src: str) -> tuple[bytes, str | None]:
    n = len(src)
    mask = bytearray(n)
    i = 0
    bol = True
    while i < n:
        ch = src[i]
        nxt = src[i + 1] if i + 1 < n else ""
        if bol and ch in " \t":
            i += 1
            continue
        if ch == "\n":
            bol = True
            i += 1
            continue
        if ch == "\r":
            i += 1
            continue
        if bol and ch == "#":
            j = i
            while j < n:
                if src[j] == "\n":
                    k = j - 1
                    if k >= 0 and src[k] == "\r":
                        k -= 1
                    if k >= 0 and src[k] == "\\":
                        j += 1
                        continue
                    break
                j += 1
            mask[i:j] = bytes([PREPROC]) * (j - i)
            i = j
            continue
        bol = False
        if ch == "/" and nxt == "/":
            j = i
            while j < n and src[j] not in "\n":
                j += 1
            mask[i:j] = bytes([COMMENT]) * (j - i)
            i = j
            continue
        if ch == "/" and nxt == "*":
            j = src.find("*/", i + 2)
            if j < 0:
                return bytes(mask), "unclosed block comment"
            j += 2
            mask[i:j] = bytes([COMMENT]) * (j - i)
            i = j
            continue
        if ch == "'":
            prev = src[i - 1] if i > 0 else ""
            following = src[i + 1] if i + 1 < n else ""
            if prev in "0123456789abcdefABCDEF" and following in "0123456789abcdefABCDEF":
                i += 1
                continue
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == "'":
                    j += 1
                    break
                if src[j] in "\n\r":
                    return bytes(mask), "unclosed character literal"
                j += 1
            else:
                return bytes(mask), "unclosed character literal"
            mask[i:j] = bytes([STRING]) * (j - i)
            i = j
            continue
        if ch == '"':
            if is_raw_string(src, i):
                j = i + 1
                while j < n and src[j] != "(":
                    if src[j] in " \t\r\n\\)" or j - i > 17:
                        return bytes(mask), "invalid raw string delimiter"
                    j += 1
                if j >= n:
                    return bytes(mask), "unclosed raw string"
                closer = ")" + src[i + 1 : j] + '"'
                k = src.find(closer, j + 1)
                if k < 0:
                    return bytes(mask), "unclosed raw string"
                j = k + len(closer)
                mask[i:j] = bytes([STRING]) * (j - i)
                i = j
                continue
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == '"':
                    j += 1
                    break
                if src[j] == "\n":
                    return bytes(mask), "unclosed string literal"
                j += 1
            else:
                return bytes(mask), "unclosed string literal"
            mask[i:j] = bytes([STRING]) * (j - i)
            i = j
            continue
        i += 1
    return bytes(mask), None


def sanitize(src: str, mask: bytes) -> str:
    return "".join(
        ch if ch in "\r\n" or mask[i] == CODE else " " for i, ch in enumerate(src)
    )


def skip_ws(s: str, i: int) -> int:
    while i < len(s) and s[i] in " \t\r\n":
        i += 1
    return i


def line_start(s: str, i: int) -> int:
    return s.rfind("\n", 0, i) + 1


def line_end(s: str, i: int) -> int:
    n = s.find("\n", i)
    return len(s) if n < 0 else n


def padded_span(s: str, start: int, end: int) -> tuple[int, int]:
    first = line_start(s, start)
    last = line_end(s, max(end - 1, start))
    prev = line_start(s, first - 1) if first > 0 else first
    nxt = line_end(s, last + 1) if last < len(s) else last
    return prev, nxt


def intersects(mask: bytes, start: int, end: int, kinds: set[int]) -> bool:
    end = min(end, len(mask))
    return any(mask[i] in kinds for i in range(max(start, 0), end))


def matching_paren(s: str, opening: int) -> int | None:
    depth = 0
    for i in range(opening, len(s)):
        if s[i] == "(":
            depth += 1
        elif s[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return None


def consume_result_type(s: str) -> int | None:
    m = re.match(r"(?:::\s*)?(?:duct\s*::\s*)?Result\s*<", s)
    if not m:
        return None
    depth = 0
    for i in range(m.end() - 1, len(s)):
        if s[i] == "<":
            depth += 1
        elif s[i] == ">":
            depth -= 1
            if depth == 0:
                return i + 1
    return None


def is_result_receiver(text: str, aliases: set[str]) -> bool:
    text = text.strip()
    if text in aliases:
        return True
    end = consume_result_type(text)
    return end is not None and text[end:].strip() == ""


def brace_stack(code: str, pos: int) -> list[int]:
    stack: list[int] = []
    for i in range(pos):
        if code[i] == "{":
            stack.append(i)
        elif code[i] == "}" and stack:
            stack.pop()
    return stack


def in_scope(code: str, alias_pos: int, use_pos: int) -> bool:
    alias = brace_stack(code, alias_pos)
    use = brace_stack(code, use_pos)
    return use[: len(alias)] == alias


def collect_aliases(code: str, pos: int) -> set[str]:
    by_name: dict[str, list[bool]] = {}
    for match in USING_RE.finditer(code):
        if match.start() >= pos or not in_scope(code, match.start(), pos):
            continue
        consumed = consume_result_type(code[match.end() :])
        is_result = False
        if consumed is not None:
            rest = code[match.end() + consumed :].lstrip()
            is_result = rest.startswith(";")
        by_name.setdefault(match.group(1), []).append(is_result)
    return {name for name, kinds in by_name.items() if len(kinds) == 1 and kinds[0]}


def innermost_block(code: str, pos: int) -> tuple[int, int]:
    depth = 0
    open_i = None
    for i in range(pos, -1, -1):
        if code[i] == "}":
            depth += 1
        elif code[i] == "{":
            if depth == 0:
                open_i = i
                break
            depth -= 1
    if open_i is None:
        return 0, len(code)
    depth = 0
    for i in range(open_i, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return open_i, i + 1
    return open_i, len(code)


def is_call_expr(expr: str) -> bool:
    expr = expr.strip()
    if not expr.endswith(")") or any(ch in expr for ch in "{}?;[="):
        return False
    match = CALL_HEAD_RE.match(expr)
    if not match:
        return False
    close = matching_paren(expr, match.end() - 1)
    return close == len(expr) - 1


def narrow_literal(text: str) -> bool:
    text = text.strip()
    if len(text) < 2 or text[0] != '"' or text[-1] != '"':
        return False
    i = 1
    while i < len(text) - 1:
        if text[i] == "\\":
            i += 2
            continue
        if text[i] == '"':
            return False
        i += 1
    return i == len(text) - 1


def parse_return(src: str, code: str, start: int, name: str) -> tuple[str, str | None, int] | None:
    if not code.startswith("return", start) or (
        start + 6 < len(code) and (code[start + 6].isalnum() or code[start + 6] == "_")
    ):
        return None
    semi = code.find(";", start)
    if semi < 0 or any(ch in code[start:semi] for ch in "\r\n"):
        return None
    body = src[start + 6 : semi].strip()
    take = rf"std\s*::\s*move\s*\(\s*{re.escape(name)}\s*\)\s*\.\s*TakeError\s*\(\s*\)"
    err = re.match(rf"(.+?)\s*::\s*Err\s*\(\s*{take}\s*\)\s*$", body, re.S)
    if err:
        return "A", err.group(1).strip(), semi + 1
    prop = re.match(
        rf"(?:duct\s*::\s*)?PropagateError\s*\(\s*{take}\s*,\s*(.+)\s*\)\s*$",
        body,
        re.S,
    )
    if prop and narrow_literal(prop.group(1)):
        return "C", prop.group(1).strip(), semi + 1
    return None


def parse_unwrap(src: str, code: str, start: int, name: str) -> tuple[str, str, int] | None:
    match = re.match(
        rf"(const\s+)?auto\s+({IDENT_RE.pattern})\s*=\s*"
        rf"std\s*::\s*move\s*\(\s*{re.escape(name)}\s*\)\s*\.\s*Unwrap\s*\(\s*\)\s*;",
        code[start:],
    )
    if not match or any(ch in code[start : start + match.end()] for ch in "\r\n"):
        return None
    const = "const auto" if match.group(1) else "auto"
    return const, match.group(2), start + match.end()


def after_line(src: str, end: int) -> int:
    if end < len(src) and src[end] == "\n":
        return end + 1
    if end < len(src) and src.startswith("\r\n", end):
        return end + 2
    return end


def find_includes(src: str, mask: bytes) -> tuple[bool, int | None, str | None]:
    has_macros = False
    insert_after_result = None
    insert_after_quoted = None
    saw_conditional_quoted = False
    preamble = True
    depth = 0
    i = 0
    n = len(src)
    while i < n:
        if src[i] in " \t\r\n":
            i += 1
            continue
        kind = mask[i] if i < len(mask) else CODE
        if kind == COMMENT:
            while i < n and mask[i] == COMMENT:
                i += 1
            continue
        if kind == PREPROC:
            end = line_end(src, i)
            line = src[i:end].rstrip("\r")
            directive = DIRECTIVE_RE.match(line)
            name = directive.group(1).lower() if directive else ""
            if name in IF_DIRECTIVES:
                depth += 1
            elif name == "endif":
                depth = max(0, depth - 1)
            elif name == "include":
                quoted = INCLUDE_RE.match(line)
                if quoted:
                    header = quoted.group(1)
                    if depth == 0:
                        if header == "engine/core/error/result_macros.h":
                            has_macros = True
                        if preamble:
                            pos = after_line(src, end)
                            insert_after_quoted = pos
                            if header == "engine/core/error/result.h":
                                insert_after_result = pos
                    else:
                        saw_conditional_quoted = True
            j = i
            while j < n and mask[j] == PREPROC:
                j += 1
            i = j if j > i else (n if end >= n else end + 1)
            continue
        if preamble:
            line = src[line_start(src, i) : line_end(src, i)]
            if MODULE_RE.match(line):
                return False, None, "module_unit"
            preamble = False
        i += 1
    if has_macros:
        return True, None, None
    if insert_after_result is not None:
        return False, insert_after_result, None
    if insert_after_quoted is not None:
        return False, insert_after_quoted, None
    if saw_conditional_quoted:
        return False, None, "conditional_include"
    return False, None, "no_safe_insert"


def newline_of(src: str) -> str:
    return "\r\n" if "\r\n" in src else "\n"


def transform_text(src: str) -> Outcome:
    mask, error = lex(src)
    if error:
        return Outcome(text=src, file_error=error)
    code = sanitize(src, mask)
    skips: Counter = Counter()
    hits: list[Hit] = []
    covered: list[tuple[int, int]] = []

    def covered_by(pos: int) -> bool:
        return any(a <= pos < b for a, b in covered)

    for auto in AUTO_RE.finditer(code):
        start, indent, name = auto.start(), auto.group(1), auto.group(2)
        if mask[start] != CODE or covered_by(start):
            continue
        expr_end = code.find(";", auto.end())
        if expr_end < 0 or any(ch in code[auto.end() : expr_end] for ch in "\r\n"):
            continue
        expr_code = code[auto.end() : expr_end]
        expr_src = src[auto.end() : expr_end].strip()
        if_pos = skip_ws(code, expr_end + 1)
        if_pat = re.compile(
            rf"if\s*\(\s*{re.escape(name)}\s*\.\s*IsErr\s*\(\s*\)\s*\)\s*\{{"
        )
        if_m = if_pat.match(code, if_pos)
        if not if_m or any(ch in code[if_pos : if_m.end()] for ch in "\r\n"):
            continue
        ret_pos = skip_ws(code, if_m.end())
        parsed = parse_return(src, code, ret_pos, name)
        if parsed is None:
            continue
        shape, payload, after_ret = parsed
        close_ws = after_ret
        close_pos = skip_ws(code, close_ws)
        if "\n" not in code[close_ws:close_pos] or close_pos >= len(code) or code[close_pos] != "}":
            continue
        after_if = close_pos + 1
        if re.match(r"\s*else\b", code[after_if:]):
            covered.append((start, after_if))
            skips["other_shape"] += 1
            continue
        if not is_call_expr(expr_code):
            covered.append((start, after_if))
            skips["other_shape"] += 1
            continue
        aliases = collect_aliases(code, ret_pos)
        if shape == "A" and not is_result_receiver(payload, aliases):
            covered.append((start, after_if))
            skips["other_shape"] += 1
            continue
        end = after_if
        unwrap = parse_unwrap(src, code, skip_ws(code, after_if), name)
        lhs_const = lhs_name = None
        if unwrap is not None:
            lhs_const, lhs_name, end = unwrap
            shape = "B"
        pad_a, pad_b = padded_span(src, start, end)
        if intersects(mask, pad_a, pad_b, {COMMENT, PREPROC}):
            covered.append((start, end))
            skips["comment_or_directive"] += 1
            continue
        block_a, block_b = innermost_block(code, start)
        token = re.compile(rf"\b{re.escape(name)}\b")
        if len(token.findall(src[block_a:block_b])) != len(token.findall(src[start:end])):
            covered.append((start, end))
            skips["r_used_elsewhere"] += 1
            continue
        extra = f", {payload}" if payload.startswith('"') else ""
        if shape == "B":
            replacement = f"{indent}DUCT_TRY_ASSIGN({lhs_const} {lhs_name}, {expr_src}{extra});"
        else:
            replacement = f"{indent}DUCT_TRY({expr_src}{extra});"
        if len(replacement) > 100:
            covered.append((start, end))
            skips["too_long"] += 1
            continue
        covered.append((start, end))
        hits.append(
            Hit(shape, start, end, replacement, src[start:end], src.count("\n", 0, start) + 1)
        )

    for match in ISERR_RE.finditer(code):
        if mask[match.start()] != CODE or covered_by(match.start()):
            continue
        skips["other_shape"] += 1

    has_macros, insert_at, include_skip = find_includes(src, mask)
    text = src
    if hits:
        if has_macros:
            for hit in reversed(hits):
                text = text[: hit.start] + hit.replacement + text[hit.end :]
        elif insert_at is not None:
            nl = newline_of(src)
            inc = MACROS_INC + nl
            for hit in reversed(hits):
                text = text[: hit.start] + hit.replacement + text[hit.end :]
            text = text[:insert_at] + inc + text[insert_at:]
        else:
            skips["missing_include"] += 1
            return Outcome(text=src, hits=[], skips=skips, include_skip=include_skip)
    return Outcome(text=text, hits=hits, skips=skips)


def skip_path(path: Path) -> bool:
    if path.suffix.lower() != ".cpp":
        return True
    return any(part in SKIP_DIRS for part in path.parts)


def collect_files(paths: list[str]) -> list[Path]:
    files: list[Path] = []
    for raw in paths:
        path = Path(raw)
        if not path.exists():
            raise FileNotFoundError(raw)
        if path.is_file():
            if not skip_path(path):
                files.append(path)
            continue
        for child in path.rglob("*.cpp"):
            if child.is_file() and not skip_path(child):
                files.append(child)
    return sorted(set(files), key=lambda item: str(item).lower())


def decode_source(data: bytes) -> tuple[bytes, str]:
    bom = b"\xef\xbb\xbf" if data.startswith(b"\xef\xbb\xbf") else b""
    return bom, data[len(bom) :].decode("utf-8")


def encode_source(bom: bytes, text: str) -> bytes:
    return bom + text.encode("utf-8")


def git_write_error(path: Path) -> str | None:
    if path.is_symlink() or not path.is_file():
        return f"{path}: not a regular file"
    top = subprocess.run(
        ["git", "-C", str(path.parent), "rev-parse", "--show-toplevel"],
        capture_output=True,
        text=True,
    )
    if top.returncode != 0:
        return f"{path}: not in a git repository"
    root = Path(top.stdout.strip()).resolve()
    rel = path.resolve().relative_to(root).as_posix()
    tracked = subprocess.run(
        ["git", "-C", str(root), "ls-files", "--", rel], capture_output=True, text=True
    )
    if tracked.returncode != 0:
        detail = tracked.stderr.strip() or "git ls-files failed"
        return f"{path}: git ls-files failed: {detail}"
    if not tracked.stdout.strip():
        return f"{path}: not tracked by git"
    status = subprocess.run(
        ["git", "-C", str(root), "status", "--porcelain", "--", rel],
        capture_output=True,
        text=True,
    )
    if status.returncode != 0:
        detail = status.stderr.strip() or "git status failed"
        return f"{path}: git status failed: {detail}"
    if status.stdout.strip():
        return f"{path}: has staged or unstaged changes"
    return None


def changed_line_ranges(old: str, new: str) -> list[tuple[int, int]]:
    old_lines = old.splitlines()
    new_lines = new.splitlines()
    ranges: list[tuple[int, int]] = []
    matcher = difflib.SequenceMatcher(a=old_lines, b=new_lines)
    for tag, _i1, _i2, j1, j2 in matcher.get_opcodes():
        if tag in {"replace", "insert"} and j1 < j2:
            ranges.append((j1 + 1, j2))
    return ranges


def format_changed_lines(path: Path, old: str, new: str, clang_format: str) -> None:
    ranges = changed_line_ranges(old, new)
    if not ranges:
        return
    args = [clang_format, "-i"]
    for start, end in ranges:
        args.append(f"--lines={start}:{end}")
    args.append(str(path))
    completed = subprocess.run(args, capture_output=True, text=True)
    if completed.returncode != 0:
        raise RuntimeError(completed.stderr.strip() or f"clang-format failed on {path}")


def process_path(path: Path) -> tuple[bytes, str, bytes, Outcome]:
    data = path.read_bytes()
    bom, text = decode_source(data)
    outcome = transform_text(text)
    return bom, text, encode_source(bom, outcome.text), outcome


def print_summary(
    hits: list[tuple[Path, Hit]],
    skips: Counter,
    file_errors: list[str],
    elapsed: float,
    per_file: list[str],
    include_skips: list[str] | None = None,
) -> None:
    counts = Counter(hit.shape for _path, hit in hits)
    print("---")
    for line in per_file:
        print(line)
    print(f"hits: A={counts['A']} B={counts['B']} C={counts['C']}")
    skip_parts = " ".join(f"{name}={skips[name]}" for name in SKIP_REASONS)
    print(f"skips: {skip_parts}")
    if file_errors:
        print("file_skips:")
        for item in file_errors:
            print(f"  {item}")
    if include_skips:
        print("include_skips:")
        for item in include_skips:
            print(f"  {item}")
    print(f"elapsed: {elapsed:.2f}s")
    samples = {}
    for path, hit in hits:
        samples.setdefault(hit.shape, (path, hit))
    for shape in "ABC":
        if shape not in samples:
            print(f"sample {shape}: 0")
            continue
        path, hit = samples[shape]
        print(f"sample {shape}: {path}:{hit.line}")
        for line in hit.original.splitlines():
            print(f"  {line}")
        print(f"  => {hit.replacement}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--paths", nargs="+", required=True)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args(argv)
    if args.apply and args.dry_run:
        print("error: --apply and --dry-run are mutually exclusive", file=sys.stderr)
        return 1
    started = time.perf_counter()
    try:
        files = collect_files(args.paths)
    except FileNotFoundError as exc:
        print(f"error: path not found: {exc}", file=sys.stderr)
        return 1
    planned: list[tuple[Path, bytes, str, bytes, Outcome]] = []
    all_hits: list[tuple[Path, Hit]] = []
    skips: Counter = Counter()
    file_errors: list[str] = []
    include_skips: list[str] = []
    per_file: list[str] = []
    for path in files:
        try:
            bom, old, new_bytes, outcome = process_path(path)
        except UnicodeDecodeError:
            file_errors.append(f"{path}: not valid UTF-8")
            continue
        skips.update(outcome.skips)
        if outcome.file_error:
            file_errors.append(f"{path}: {outcome.file_error}")
            continue
        if outcome.include_skip:
            include_skips.append(f"{path}: {outcome.include_skip}")
        all_hits.extend((path, hit) for hit in outcome.hits)
        if outcome.hits:
            per_file.append(f"{path}: {len(outcome.hits)} hit(s)")
        if new_bytes != encode_source(bom, old):
            planned.append((path, bom, old, new_bytes, outcome))
            if not args.apply:
                diff = difflib.unified_diff(
                    old.splitlines(keepends=True),
                    outcome.text.splitlines(keepends=True),
                    fromfile=str(path),
                    tofile=str(path),
                )
                sys.stdout.writelines(diff)
    print_summary(
        all_hits,
        skips,
        file_errors,
        time.perf_counter() - started,
        per_file,
        include_skips,
    )
    if not args.apply:
        return 0
    if not planned:
        return 0
    clang_format = which_clang_format()
    if not clang_format:
        print("error: clang-format is not available; no files written", file=sys.stderr)
        return 1
    rejected = []
    writable = []
    for item in planned:
        error = git_write_error(item[0])
        if error:
            rejected.append(error)
        else:
            writable.append(item)
    if rejected:
        for error in rejected:
            print(f"error: {error}", file=sys.stderr)
        if not writable:
            return 1
    for path, _bom, old, new_bytes, outcome in writable:
        path.write_bytes(new_bytes)
        format_changed_lines(path, old, outcome.text, clang_format)
    return 1 if rejected else 0


if __name__ == "__main__":
    sys.exit(main())
