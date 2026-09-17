from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

from .checks import run_checks
from .fixture_validation import validate_builtin_fixtures
from .generate import render_output_map, write_outputs
from .model import Violation
from .parser import parse_docs


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="archmap")
    parser.add_argument("--docs", default="docs", help="docs root path")
    parser.add_argument("--repo-root", default=".", help="repository root path")
    parser.add_argument("--json", action="store_true", help="print machine-readable violations")
    subparsers = parser.add_subparsers(dest="command", required=True)

    check = subparsers.add_parser("check")
    check.add_argument("--strict", action="store_true", help="treat warnings as errors")
    check.add_argument("--strict-cmake-parity", action="store_true", help="treat cmake extra deps as errors")
    check.add_argument("--generated", action="store_true", help="check generated outputs are fresh")
    check.add_argument(
        "--allow-empty",
        action="store_true",
        help="accept a scan that finds no architecture documents",
    )

    generate = subparsers.add_parser("generate")
    generate.add_argument("--obsidian", action="store_true", help="include Obsidian wikilinks")

    subparsers.add_parser("validate-fixtures")
    args = parser.parse_args(argv)

    try:
        if args.command == "validate-fixtures":
            return _validate_fixtures()
        docs_root = Path(args.docs)
        repo_root = Path(args.repo_root)
        if not docs_root.is_dir():
            print(f"archmap: docs root not found: {docs_root}", file=sys.stderr)
            return 2
        graph = parse_docs(docs_root, repo_root=repo_root)
        if args.command == "generate":
            violations = run_checks(graph)
            write_outputs(graph, obsidian=args.obsidian)
            _print_violations(violations, as_json=args.json)
            return 1 if any(v.severity == "error" for v in violations) else 0
        if args.command == "check":
            scanned_docs = _scanned_doc_count(docs_root)
            if scanned_docs == 0:
                print(
                    f"archmap: scanned 0 documentation files under {docs_root}",
                    file=sys.stderr,
                )
                if not args.allow_empty:
                    print(
                        "archmap: pass --allow-empty to accept an empty documentation scan",
                        file=sys.stderr,
                    )
                    return 1
            if args.generated:
                return _generated_fresh_exit(repo_root, graph, as_json=args.json)
            violations = run_checks(graph, strict_cmake_parity=args.strict_cmake_parity)
            _print_violations(violations, as_json=args.json)
            if any(v.severity == "error" or args.strict for v in violations):
                return 1
            return 0
    except Exception as exc:
        print(f"archmap internal error: {exc}", file=sys.stderr)
        return 2
    return 2


def _scanned_doc_count(docs_root: Path) -> int:
    count = 0
    architecture_root = docs_root / "architecture"
    if architecture_root.is_dir():
        count += sum(1 for _ in architecture_root.glob("**/*.md"))
    standards_root = docs_root / "standards"
    if standards_root.is_dir():
        count += sum(1 for _ in standards_root.glob("*.md"))
    return count


def _print_violations(violations, *, as_json: bool) -> None:
    if as_json:
        print(
            json.dumps(
                [
                    {
                        "rule_id": violation.rule_id,
                        "severity": violation.severity,
                        "module_id": violation.module_id,
                        "message": violation.message,
                        "fix_hint": violation.fix_hint,
                        "file": str(violation.file) if violation.file else None,
                    }
                    for violation in violations
                ],
                indent=2,
                ensure_ascii=False,
            )
        )
        return
    if not violations:
        print("archmap: clean")
        return
    for violation in violations:
        module = violation.module_id or "-"
        file_part = f"{violation.file}: " if violation.file else ""
        print(f"[{violation.severity}] {module}:{violation.rule_id}: {file_part}{violation.message}")
        print(f"  fix: {violation.fix_hint}")


def _generated_fresh_exit(repo_root: Path, graph, *, as_json: bool) -> int:
    violations = run_checks(graph)
    if any(violation.severity == "error" for violation in violations):
        _print_violations(violations, as_json=as_json)
        return 1

    generated_violations: list[Violation] = []
    outputs = render_output_map(graph)
    for path, expected in outputs.items():
        if not path.exists():
            generated_violations.append(
                Violation("generated-fresh", "error", None, f"{path} is missing", "Run archmap generate and commit the generated output", path)
            )
            continue
        actual = path.read_text(encoding="utf-8")
        if actual != expected:
            generated_violations.append(
                Violation("generated-fresh", "error", None, f"{path} is stale", "Run archmap generate and commit the generated output", path)
            )

    generated_violations.extend(_git_status_violations(repo_root, list(outputs)))
    _print_violations(generated_violations, as_json=as_json)
    return 1 if generated_violations else 0


def _git_status_violations(repo_root: Path, paths: list[Path]) -> list[Violation]:
    repo_root = repo_root.resolve()
    relative_paths = [_relative_to_repo(repo_root, path) for path in paths]
    result = subprocess.run(
        ["git", "status", "--porcelain", "--", *relative_paths],
        cwd=repo_root,
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        return [
            Violation(
                "generated-fresh",
                "error",
                None,
                "git status failed while checking generated outputs",
                result.stderr.strip() or "Run from a Git worktree",
            )
        ]
    return [
        Violation(
            "generated-fresh",
            "error",
            None,
            f"generated output has uncommitted git status: {line}",
            "Commit regenerated outputs or restore them",
        )
        for line in result.stdout.splitlines()
        if line.strip()
    ]


def _relative_to_repo(repo_root: Path, path: Path) -> str:
    return path.resolve().relative_to(repo_root).as_posix()


def _validate_fixtures() -> int:
    messages = validate_builtin_fixtures()
    if messages:
        for message in messages:
            print(message, file=sys.stderr)
        return 1
    print("archmap fixtures: clean")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
