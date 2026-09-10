#!/usr/bin/env python3
"""Scan production identifiers against docs/engineering/naming-contract.md.

Default mode fails when a candidate is missing from the baseline or a baseline
entry no longer exists. --advisory prints category counts and up to ten
candidates, then exits 0; scan exceptions still fail. --report prints every
candidate. --write-baseline rewrites the baseline file.
"""

from __future__ import annotations

import argparse
import re
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_error_policy import sanitize_cpp  # noqa: E402

PRODUCTION_ROOTS = ("engine", "editor-app", "runtime-app")
SOURCE_SUFFIXES = {".h", ".hpp", ".cpp"}
SKIP_DIR_NAMES = {".git", "build", "extern", "__pycache__"}

MAX_TYPE_WORDS = 4
MAX_FUNCTION_WORDS = 5
ADVISORY_SAMPLE_LIMIT = 10

# Namespace segments that carry no domain meaning and are never treated as echoed.
NEUTRAL_NAMESPACE_SEGMENTS = {"duct", "detail", "internal", "impl"}
# Backend implementation namespaces: the prefix identifies which implementation of a shared
# contract a type is (vulkan::VulkanDevice next to d3d12::D3D12Device), so it is not an echo.
BACKEND_NAMESPACE_SEGMENTS = {"vulkan", "d3d12", "win32", "sdl3"}

# Words that often turn a name into a sentence or condition. One is enough to report a review candidate.
CLAUSE_WORDS = {"When", "Unless", "Until", "While", "Already", "Whether", "Because"}
# `If` is tolerated as a one-word guard suffix such as ReleaseIfOwned; longer tails need a duty check.
MAX_WORDS_AFTER_IF = 1
# Words that may join two real alternatives or map input to output. Two or more are reported.
CONNECTOR_WORDS = {"For", "Or", "And", "With", "Without", "After", "Before", "At"}
MAX_WORDS_AFTER_CONNECTOR = 3
# Fixed phrases whose connector is part of an idiom, not a clause.
CONNECTOR_IDIOMS = (("Wait", "For"), ("For", "Each"))
# A single trailing `Or<Word>` names a fallback (DebugNameOrEmpty) and is not a clause.
FALLBACK_CONNECTOR = "Or"

# Suffixes that often hide duty. Scanner reports them for review; they are not banned words.
DUTY_REVIEW_SUFFIXES = (
    "Info",
    "Data",
    "Item",
    "Manager",
    "Helper",
    "Helpers",
    "Util",
    "Utils",
    "Utility",
    "Utilities",
    "Common",
    "Misc",
    "Completion",
    "Result",
    "Tracker",
    "Service",
    "Coordinator",
    "Broker",
    "Provider",
    "Wrapper",
)

# Third-party identifiers that appear in project headers but are not ours to rename.
EXTERNAL_PREFIXES = ("Vk", "VK_", "D3D12", "DXGI", "ID3D12", "IDXGI", "SDL", "ImGui", "ImGuizmo", "ImDraw", "ImVec", "ImFont")

WORD_PATTERN = re.compile(r"D3D12|[A-Z][a-z]+\d*|[A-Z]+\d*(?![a-z])|[a-z]+\d*|\d+")

TYPE_DECLARATION = re.compile(
    r"\b(?:struct|class|enum\s+class|enum|union)\s+"
    r"(?:alignas\([^)]*\)\s*)?(?:\[\[[^\]]*\]\]\s*)?"
    r"([A-Z][A-Za-z0-9]*)\b(?!\s*::)"
)
ALIAS_DECLARATION = re.compile(r"\busing\s+([A-Z][A-Za-z0-9]*)\s*=")
TRAILING_RETURN_FUNCTION = re.compile(
    r"\bauto\s+(?:[A-Z][A-Za-z0-9]*::)*([A-Z][A-Za-z0-9]*)\s*\("
)
LEADING_RETURN_FUNCTION = re.compile(
    r"^[ \t]*(?:(?:static|virtual|constexpr|inline|explicit|friend|\[\[nodiscard\]\])\s+)*"
    r"(?:const\s+)?(?!return\b|case\b|throw\b|delete\b|new\b|sizeof\b|using\b|typedef\b"
    r"|template\b|co_return\b|co_await\b|else\b|goto\b)"
    r"[A-Za-z_][\w:]*(?:<[^;{}()]*>)?(?:\s*[*&]+)?\s+"
    r"(?:[A-Z][A-Za-z0-9]*::)*([A-Z][A-Za-z0-9]*)\s*\(",
    re.MULTILINE,
)
NAMESPACE_OPEN = re.compile(r"\bnamespace\s+([A-Za-z_][\w:]*)\s*\{")


@dataclass(frozen=True)
class Violation:
    category: str
    identifier: str
    path: str
    line: int
    detail: str

    @property
    def key(self) -> tuple[str, str]:
        return (self.category, self.identifier)


def split_words(identifier: str) -> list[str]:
    return WORD_PATTERN.findall(identifier)


def is_external(identifier: str) -> bool:
    return identifier.startswith(EXTERNAL_PREFIXES)


def pascal_words(namespace_segment: str) -> list[str]:
    return [part.capitalize() for part in namespace_segment.split("_") if part]


def strip_idioms(words: list[str]) -> list[str]:
    result = list(words)
    for first, second in CONNECTOR_IDIOMS:
        for index in range(len(result) - 1):
            if result[index] == first and result[index + 1] == second:
                result[index : index + 2] = [first + second]
                break
    if len(result) >= 3 and result[-2] == FALLBACK_CONNECTOR:
        result = result[:-2] + [result[-2] + result[-1]]
    return result


def clause_problem(words: list[str]) -> str | None:
    clause = [word for word in words if word in CLAUSE_WORDS]
    if clause:
        return f"condition word {clause[0]!r} needs a duty check; it may be a real distinction"
    if "If" in words:
        trailing = len(words) - words.index("If") - 1
        if trailing > MAX_WORDS_AFTER_IF:
            return f"{trailing} words after 'If'; needs a duty check, not an automatic shorten"
    words = strip_idioms(words)
    connector_positions = [index for index, word in enumerate(words) if word in CONNECTOR_WORDS]
    if len(connector_positions) >= 2:
        return "more than one connector word; needs a duty check"
    if connector_positions:
        trailing = len(words) - connector_positions[0] - 1
        if trailing > MAX_WORDS_AFTER_CONNECTOR:
            return (
                f"{trailing} words after {words[connector_positions[0]]!r}; "
                "needs a duty check, not an automatic shorten"
            )
    return None


def namespace_ranges(code: str) -> list[tuple[int, int, list[str]]]:
    """Return (open, close, segments) for every namespace block."""
    opens = {match.end() - 1: match.group(1) for match in NAMESPACE_OPEN.finditer(code)}
    ranges: list[tuple[int, int, list[str]]] = []
    stack: list[tuple[int, str | None]] = []
    for index, character in enumerate(code):
        if character == "{":
            stack.append((index, opens.get(index)))
        elif character == "}" and stack:
            open_index, name = stack.pop()
            if name is not None:
                ranges.append((open_index, index, name.split("::")))
    return ranges


def enclosing_namespace(ranges: list[tuple[int, int, list[str]]], offset: int) -> list[str]:
    segments: list[str] = []
    for open_index, close_index, names in sorted(ranges):
        if open_index < offset < close_index:
            segments.extend(names)
    return segments


def line_number(source: str, offset: int) -> int:
    return source.count("\n", 0, offset) + 1


def iter_sources(root: Path, scoped: list[Path] | None):
    roots = scoped if scoped else [root / name for name in PRODUCTION_ROOTS]
    for source_root in roots:
        if source_root.is_file():
            yield source_root
            continue
        if not source_root.is_dir():
            continue
        for path in source_root.rglob("*"):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            if any(part in SKIP_DIR_NAMES for part in path.relative_to(root).parts):
                continue
            yield path


def declared_identifiers(code: str):
    """Yield (kind, identifier, offset) for project declarations in sanitized code."""
    for match in TYPE_DECLARATION.finditer(code):
        yield "type", match.group(1), match.start(1)
    for match in ALIAS_DECLARATION.finditer(code):
        yield "type", match.group(1), match.start(1)
    seen: set[int] = set()
    for pattern in (TRAILING_RETURN_FUNCTION, LEADING_RETURN_FUNCTION):
        for match in pattern.finditer(code):
            if match.start(1) in seen:
                continue
            seen.add(match.start(1))
            yield "function", match.group(1), match.start(1)


def file_violations(relative_path: str, source: str) -> list[Violation]:
    code = sanitize_cpp(source)
    ranges = namespace_ranges(code)
    violations: list[Violation] = []

    def report(category: str, identifier: str, offset: int, detail: str) -> None:
        violations.append(
            Violation(category, identifier, relative_path, line_number(source, offset), detail)
        )

    for kind, identifier, offset in declared_identifiers(code):
        if is_external(identifier):
            continue
        words = split_words(identifier)
        if not words:
            continue

        budget = MAX_TYPE_WORDS if kind == "type" else MAX_FUNCTION_WORDS
        if len(words) > budget:
            report(f"{kind}-words", identifier, offset, f"{len(words)} words, budget {budget}")

        clause = clause_problem(words)
        if clause is not None:
            report("clause", identifier, offset, clause)

        if kind == "type":
            for segment in enclosing_namespace(ranges, offset):
                if segment in NEUTRAL_NAMESPACE_SEGMENTS or segment in BACKEND_NAMESPACE_SEGMENTS:
                    continue
                needle = pascal_words(segment)
                if len(words) > len(needle) and words[: len(needle)] == needle:
                    report(
                        "namespace-echo",
                        identifier,
                        offset,
                        f"starts with enclosing namespace {segment!r}",
                    )
                    break

        if kind == "type" and len(words) > 1 and words[-1] in DUTY_REVIEW_SUFFIXES:
            report(
                "suffix",
                identifier,
                offset,
                f"suffix {words[-1]!r} needs a duty check; not an automatic rename",
            )

    return violations


def collect(root: Path, scoped: list[Path] | None) -> list[Violation]:
    violations: list[Violation] = []
    for path in iter_sources(root, scoped):
        source = path.read_text(encoding="utf-8", errors="replace")
        relative = path.relative_to(root).as_posix()
        violations.extend(file_violations(relative, source))
    return violations


def dedupe(violations: list[Violation]) -> dict[tuple[str, str], Violation]:
    first: dict[tuple[str, str], Violation] = {}
    for violation in sorted(violations, key=lambda v: (v.category, v.identifier, v.path, v.line)):
        first.setdefault(violation.key, violation)
    return first


def load_allowlist(path: Path) -> set[str]:
    if not path.is_file():
        return set()
    allowed: set[str] = set()
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        allowed.add(line.split("\t", 1)[0].strip())
    return allowed


def load_baseline(path: Path) -> set[tuple[str, str]]:
    if not path.is_file():
        return set()
    keys: set[tuple[str, str]] = set()
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) >= 2:
            keys.add((parts[0], parts[1]))
    return keys


def write_baseline(path: Path, violations: dict[tuple[str, str], Violation]) -> None:
    lines = [
        "# Generated by tools/check_naming_budget.py --write-baseline. Do not edit by hand.",
        "# category\tidentifier\tfirst declaration",
    ]
    for key in sorted(violations):
        violation = violations[key]
        lines.append(f"{violation.category}\t{violation.identifier}\t{violation.path}:{violation.line}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def print_report(violations: dict[tuple[str, str], Violation]) -> None:
    by_file: dict[str, list[Violation]] = {}
    for violation in violations.values():
        by_file.setdefault(violation.path, []).append(violation)
    for path in sorted(by_file):
        print(path)
        for violation in sorted(by_file[path], key=lambda v: (v.line, v.category)):
            print(f"  L{violation.line} [{violation.category}] {violation.identifier}: {violation.detail}")
    counts = Counter(v.category for v in violations.values())
    print()
    print("totals:", ", ".join(f"{category}={count}" for category, count in sorted(counts.items())))


def print_advisory(violations: dict[tuple[str, str], Violation]) -> None:
    counts = Counter(v.category for v in violations.values())
    parts = [f"total={len(violations)}"]
    parts.extend(f"{category}={count}" for category, count in sorted(counts.items()))
    print("naming candidates: " + ", ".join(parts))
    samples = sorted(
        violations.values(),
        key=lambda v: (v.category, v.identifier, v.path, v.line),
    )[:ADVISORY_SAMPLE_LIMIT]
    for violation in samples:
        print(
            f"  {violation.path}:{violation.line}: [{violation.category}] "
            f"{violation.identifier}: {violation.detail}"
        )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--baseline", type=Path, default=Path("tools/naming_budget_baseline.txt"))
    parser.add_argument("--allowlist", type=Path, default=Path("tools/naming_budget_allowlist.txt"))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--advisory",
        action="store_true",
        help="print category counts and up to 10 candidates, then exit 0",
    )
    mode.add_argument("--write-baseline", action="store_true", help="overwrite the baseline with current debt")
    mode.add_argument("--report", action="store_true", help="print every current violation grouped by file")
    parser.add_argument("paths", nargs="*", type=Path, help="restrict scanning to these paths (report/planning use)")
    args = parser.parse_args()

    root = args.root.resolve()
    scoped = [(root / p).resolve() for p in args.paths] if args.paths else None
    allowed = load_allowlist(root / args.allowlist)
    current = {
        key: violation
        for key, violation in dedupe(collect(root, scoped)).items()
        if violation.identifier not in allowed
    }

    if args.advisory:
        print_advisory(current)
        return 0

    if args.report:
        try:
            print_report(current)
        except (BrokenPipeError, OSError):
            pass
        return 0

    if args.write_baseline:
        if scoped:
            print("--write-baseline must scan the whole production tree; drop the path arguments")
            return 2
        write_baseline(root / args.baseline, current)
        print(f"baseline written: {len(current)} entries")
        return 0

    baseline = load_baseline(root / args.baseline)
    new_keys = sorted(set(current) - baseline)
    stale_keys = sorted(baseline - set(current))

    for key in new_keys:
        violation = current[key]
        print(
            f"{violation.path}:{violation.line}: [{violation.category}] {violation.identifier}: "
            f"{violation.detail}"
        )
    if stale_keys:
        print(f"{len(stale_keys)} baseline entries no longer exist; run --write-baseline to record the progress:")
        for category, identifier in stale_keys[:20]:
            print(f"  {category}\t{identifier}")

    if new_keys or stale_keys:
        print(
            f"naming budget: {len(new_keys)} new violation(s), {len(stale_keys)} stale baseline entr(y/ies); "
            f"see docs/engineering/naming-contract.md"
        )
        return 1
    print(f"naming budget: no new violations ({len(baseline)} baseline entries remaining)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
