#!/usr/bin/env python3
"""Classify changed paths or the complete tracked tree for hosted CI, deep audits, and GPU
evidence."""

import argparse
import fnmatch
import json
import os
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path, PurePosixPath


GPU_GATE_PATTERNS = (
    ".github/workflows/**",
    "CMakePresets.json",
    "cmake/**",
    "engine/rendering/**",
    "engine/application/**",
    "engine/platform/**",
    "shaders/**",
    "tests/integration/rendering/**",
    "tests/integration/application/**",
    "tests/shared/rendering/**",
    "tests/unit/rendering/**",
    "tests/unit/rendering_vulkan/**",
    "tests/data/**",
    "tools/benchmark/**",
    "tools/ci/**",
    "tools/tests/test_ci_path_classification.py",
    "docs/plans/batch-rf-*.md",
    "docs/plans/rendering-industrial-foundation-plan.md",
    "docs/architecture/05-infrastructure/testing-gates.md",
    "docs/architecture/01-core/03*.md",
    "docs/architecture/02-systems/gpu-feature-profile.md",
)

CPP_SKIP_PATTERNS = (
    "*.md",
    "docs/**",
    ".github/ISSUE_TEMPLATE/**",
)

CONCURRENCY_AUDIT_PATTERNS = (
    "engine/application/**",
    "engine/core/log/async_log_sink.*",
    "engine/jobs/**",
    "engine/networking/**",
    "engine/rendering/**",
    "engine/resource/**",
    "tests/integration/**",
    "tests/unit/jobs/**",
    "tests/unit/networking/**",
    "tests/unit/rendering/**",
)

BENCHMARK_AUDIT_PATTERNS = (
    "CMakeLists.txt",
    "CMakePresets.json",
    "cmake/**",
    "engine/core/**",
    "engine/math/**",
    "engine/serialization/**",
    "tests/benchmark/**",
    "tools/benchmark/**",
    "docs/reference/benchmark/**",
)


@dataclass(frozen=True)
class Classification:
    mode: str
    requires_cpp: bool
    requires_sanitizers: bool
    requires_concurrency_audit: bool
    requires_benchmark: bool
    requires_gpu: bool
    cpp_paths: list[str]
    concurrency_paths: list[str]
    benchmark_paths: list[str]
    matched_paths: list[str]
    matched_patterns: list[str]

    def as_dict(self) -> dict[str, object]:
        return {
            "mode": self.mode,
            "requires_cpp": self.requires_cpp,
            "requires_sanitizers": self.requires_sanitizers,
            "requires_concurrency_audit": self.requires_concurrency_audit,
            "requires_benchmark": self.requires_benchmark,
            "requires_gpu": self.requires_gpu,
            "cpp_paths": self.cpp_paths,
            "concurrency_paths": self.concurrency_paths,
            "benchmark_paths": self.benchmark_paths,
            "matched_paths": self.matched_paths,
            "matched_patterns": self.matched_patterns,
        }


def normalize_path(path: str) -> str:
    normalized = path.strip().replace("\\", "/")
    while normalized.startswith("./"):
        normalized = normalized[2:]
    return PurePosixPath(normalized).as_posix()


def _matches_any(path: str, patterns: tuple[str, ...]) -> bool:
    return any(fnmatch.fnmatchcase(path, pattern) for pattern in patterns)


def _matching_paths(paths: list[str], patterns: tuple[str, ...]) -> list[str]:
    return [path for path in paths if _matches_any(path, patterns)]


def classify_paths(paths: list[str], *, mode: str = "paths") -> Classification:
    normalized_paths = [normalize_path(path) for path in paths if path.strip()]
    cpp_paths = [
        path for path in normalized_paths if not _matches_any(path, CPP_SKIP_PATTERNS)
    ]
    concurrency_paths = _matching_paths(normalized_paths, CONCURRENCY_AUDIT_PATTERNS)
    benchmark_paths = _matching_paths(normalized_paths, BENCHMARK_AUDIT_PATTERNS)
    matched_paths: list[str] = []
    matched_patterns: list[str] = []

    for path in normalized_paths:
        for pattern in GPU_GATE_PATTERNS:
            if fnmatch.fnmatchcase(path, pattern):
                matched_paths.append(path)
                matched_patterns.append(pattern)
                break

    # An empty or unavailable diff must fail closed. Manual dispatches can provide an explicit
    # representative path when they intentionally want a narrower classification.
    requires_cpp = not normalized_paths or bool(cpp_paths)
    return Classification(
        mode=mode,
        requires_cpp=requires_cpp,
        requires_sanitizers=requires_cpp,
        requires_concurrency_audit=bool(concurrency_paths),
        requires_benchmark=bool(benchmark_paths),
        requires_gpu=bool(matched_paths),
        cpp_paths=cpp_paths,
        concurrency_paths=concurrency_paths,
        benchmark_paths=benchmark_paths,
        matched_paths=matched_paths,
        matched_patterns=matched_patterns,
    )


def full_audit_paths(repo_root: Path | None = None) -> list[str]:
    """Return every tracked path for a complete manual audit of the repository tree."""
    result = subprocess.run(
        ["git", "ls-files"],
        cwd=repo_root,
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or "git ls-files failed")
    return [line for line in result.stdout.splitlines() if line.strip()]


def classify_full_audit(paths: list[str]) -> Classification:
    """Classify the complete tracked path set; the hosted workflow dispatches manually."""
    return classify_paths(paths, mode="full")


def _changed_paths_from_git(base_ref: str, head_ref: str) -> list[str]:
    result = subprocess.run(
        ["git", "diff", "--name-only", f"{base_ref}...{head_ref}"],
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or "git diff failed")
    return [line for line in result.stdout.splitlines() if line.strip()]


def _write_github_outputs(classification: Classification) -> None:
    output_path = os.environ.get("GITHUB_OUTPUT")
    if not output_path:
        return

    with open(output_path, "a", encoding="utf-8") as output:
        output.write(f"mode={classification.mode}\n")
        output.write(f"requires_cpp={str(classification.requires_cpp).lower()}\n")
        output.write(
            f"requires_sanitizers={str(classification.requires_sanitizers).lower()}\n"
        )
        output.write(
            "requires_concurrency_audit="
            f"{str(classification.requires_concurrency_audit).lower()}\n"
        )
        output.write(
            f"requires_benchmark={str(classification.requires_benchmark).lower()}\n"
        )
        output.write(f"requires_gpu={str(classification.requires_gpu).lower()}\n")
        for name, paths in (
            ("cpp_paths", classification.cpp_paths),
            ("concurrency_paths", classification.concurrency_paths),
            ("benchmark_paths", classification.benchmark_paths),
            ("matched_paths", classification.matched_paths),
        ):
            output.write(f"{name}<<EOF\n")
            for path in paths:
                output.write(f"{path}\n")
            output.write("EOF\n")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-ref", help="Base Git ref for git diff --name-only.")
    parser.add_argument("--head-ref", help="Head Git ref for git diff --name-only.")
    parser.add_argument("--path", action="append", default=[], help="Changed path; repeatable.")
    parser.add_argument(
        "--from-stdin",
        action="store_true",
        help="Read changed paths from stdin, one path per line.",
    )
    parser.add_argument(
        "--full",
        action="store_true",
        help=(
            "Manually audit the complete tracked tree instead of a diff; cannot be combined "
            "with --path, --from-stdin, --base-ref, or --head-ref."
        ),
    )
    parser.add_argument(
        "--format",
        choices=("json", "github"),
        default="json",
        help="Output format. github also writes GITHUB_OUTPUT when available.",
    )
    args = parser.parse_args(argv)

    try:
        if args.full:
            if args.path or args.from_stdin or args.base_ref or args.head_ref:
                parser.error(
                    "--full audits the complete tracked tree and cannot be combined with "
                    "--path, --from-stdin, --base-ref, or --head-ref"
                )
            classification = classify_full_audit(full_audit_paths())
        else:
            paths: list[str] = list(args.path)
            if args.from_stdin:
                paths.extend(sys.stdin.read().splitlines())
            if args.base_ref or args.head_ref:
                if not args.base_ref or not args.head_ref:
                    parser.error("--base-ref and --head-ref must be provided together")
                paths.extend(_changed_paths_from_git(args.base_ref, args.head_ref))
            classification = classify_paths(paths)
    except RuntimeError as exc:
        print(f"classify_changed_paths: error: {exc}", file=sys.stderr)
        return 2

    _write_github_outputs(classification)

    if args.format == "github":
        print(f"mode={classification.mode}")
        print(f"requires_cpp={str(classification.requires_cpp).lower()}")
        print(f"requires_sanitizers={str(classification.requires_sanitizers).lower()}")
        print(
            "requires_concurrency_audit="
            f"{str(classification.requires_concurrency_audit).lower()}"
        )
        print(f"requires_benchmark={str(classification.requires_benchmark).lower()}")
        print(f"requires_gpu={str(classification.requires_gpu).lower()}")
        if classification.matched_paths:
            print("matched_paths:")
            for path in classification.matched_paths:
                print(f"  {path}")
    else:
        print(json.dumps(classification.as_dict(), indent=2))

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
