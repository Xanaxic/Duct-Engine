#!/usr/bin/env python3
"""Classify changed paths that require the strict GPU rendering gate."""

import argparse
import fnmatch
import json
import os
import subprocess
import sys
from dataclasses import dataclass
from pathlib import PurePosixPath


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
    "tools/tests/test_ci_gpu_*.py",
    "docs/plans/batch-rf-*.md",
    "docs/plans/rendering-industrial-foundation-plan.md",
    "docs/architecture/05-infrastructure/testing-gates.md",
    "docs/architecture/01-core/03*.md",
    "docs/architecture/02-systems/gpu-feature-profile.md",
)


@dataclass(frozen=True)
class Classification:
    requires_gpu: bool
    matched_paths: list[str]
    matched_patterns: list[str]

    def as_dict(self) -> dict[str, object]:
        return {
            "requires_gpu": self.requires_gpu,
            "matched_paths": self.matched_paths,
            "matched_patterns": self.matched_patterns,
        }


def normalize_path(path: str) -> str:
    normalized = path.strip().replace("\\", "/")
    while normalized.startswith("./"):
        normalized = normalized[2:]
    return PurePosixPath(normalized).as_posix()


def classify_paths(paths: list[str]) -> Classification:
    matched_paths: list[str] = []
    matched_patterns: list[str] = []

    for raw_path in paths:
        if not raw_path.strip():
            continue
        path = normalize_path(raw_path)
        for pattern in GPU_GATE_PATTERNS:
            if fnmatch.fnmatchcase(path, pattern):
                matched_paths.append(path)
                matched_patterns.append(pattern)
                break

    return Classification(
        requires_gpu=bool(matched_paths),
        matched_paths=matched_paths,
        matched_patterns=matched_patterns,
    )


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
        output.write(f"requires_gpu={str(classification.requires_gpu).lower()}\n")
        output.write("matched_paths<<EOF\n")
        for path in classification.matched_paths:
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
        "--format",
        choices=("json", "github"),
        default="json",
        help="Output format. github also writes GITHUB_OUTPUT when available.",
    )
    args = parser.parse_args(argv)

    paths: list[str] = list(args.path)
    if args.from_stdin:
        paths.extend(sys.stdin.read().splitlines())
    if args.base_ref or args.head_ref:
        if not args.base_ref or not args.head_ref:
            parser.error("--base-ref and --head-ref must be provided together")
        paths.extend(_changed_paths_from_git(args.base_ref, args.head_ref))

    classification = classify_paths(paths)
    _write_github_outputs(classification)

    if args.format == "github":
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
