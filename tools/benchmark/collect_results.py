"""collect_results.py — merge per-target benchmark JSONs into one aggregate file.

Usage:
    python tools/benchmark/collect_results.py \\
        --input-dir build/debug-msvc-ninja/benchmark-results \\
        --output    build/debug-msvc-ninja/benchmark-results.json

Input:  directory of <target>.json files, each produced by a benchmark process.
Output: single benchmark-results.json with all cases merged.

Schema contract (A1 → A2 hard input):
  - Each input file must have schemaVersion == 1.
  - All input files must share identical environment dicts; mixed environments → error exit.
  - CLI default expects the current benchmark target set; missing or extra target JSONs → error.
  - Each case in the output retains all per-case fields (batchCount, warmupIterations, iterations)
    plus a "target" field indicating which process produced it.
  - Empty input directory → explicit error, no output written.

Exit codes: 0 = success, non-zero = any validation failure.
"""
from __future__ import annotations

import argparse
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

from fingerprint import validate_results_document

SUPPORTED_SCHEMA_VERSION = 1
DEFAULT_EXPECTED_TARGETS: tuple[str, ...] = (
    "duct_bench_mat4",
    "duct_bench_vec3",
    "duct_bench_simd",
    "duct_bench_culling",
    "duct_bench_bvh",
    "duct_bench_noise",
    "duct_bench_core_memory_allocator",
    "duct_bench_core_memory_scratch_allocator",
    "duct_bench_core_memory_allocator_adapter",
    "duct_bench_core_config_cvar_snapshot",
    "duct_bench_core_hash_string_id",
    "duct_bench_core_identity_generational_pool",
    "duct_bench_core_io_vfs",
    "duct_bench_core_log",
    "duct_bench_core_reflection_metadata",
    "duct_bench_core_time",
    "duct_bench_serialization_reflection_marshal",
)


def _load_and_validate(path: Path) -> dict:
    """Load one per-target JSON and perform schema validation.

    Raises ValueError with a descriptive message on any problem.
    """
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise ValueError(f"{path}: invalid JSON — {exc}") from exc

    data = validate_results_document(
        data,
        path,
        require_top_level_target=True,
        require_case_target=False,
    )
    target = data["target"]
    if path.stem != target:
        raise ValueError(f"{path}: filename stem {path.stem!r} does not match target {target!r}")
    return data


def _environments_equal(env_a: dict, env_b: dict) -> bool:
    """Return True iff two environment dicts are identical (key-for-key, value-for-value)."""
    return env_a == env_b


def collect(input_dir: Path, output: Path, expected_targets: set[str] | None = None) -> int:
    """Scan input_dir for *.json, validate and merge; write to output.

    Returns 0 on success, 1 on any error.
    """
    json_files = sorted(input_dir.glob("*.json"))
    if not json_files:
        print(
            f"error: no benchmark result files found in {input_dir}",
            file=sys.stderr,
        )
        return 1

    # Exclude the aggregate output file itself if it happens to live in input_dir.
    json_files = [f for f in json_files if f.resolve() != output.resolve()]
    if not json_files:
        print(
            f"error: no benchmark result files found in {input_dir} "
            "(only the aggregate output file was present)",
            file=sys.stderr,
        )
        return 1

    targets: list[dict] = []
    errors: list[str] = []

    for path in json_files:
        try:
            targets.append(_load_and_validate(path))
        except ValueError as exc:
            errors.append(str(exc))

    if errors:
        for msg in errors:
            print(f"error: {msg}", file=sys.stderr)
        return 1

    observed_targets = [tgt["target"] for tgt in targets]
    if len(set(observed_targets)) != len(observed_targets):
        print(
            f"error: duplicate benchmark target result files: {sorted(observed_targets)}",
            file=sys.stderr,
        )
        return 1

    if expected_targets is not None:
        observed_set = set(observed_targets)
        missing = sorted(expected_targets - observed_set)
        unexpected = sorted(observed_set - expected_targets)
        if missing or unexpected:
            print(
                "error: benchmark result target set mismatch.\n"
                f"  Missing expected targets: {missing}\n"
                f"  Unexpected targets: {unexpected}",
                file=sys.stderr,
            )
            return 1

    # Validate environment consistency — all files must have the same environment.
    reference_env = targets[0]["environment"]
    reference_target = targets[0].get("target", json_files[0].stem)
    for i, (tgt, path) in enumerate(zip(targets[1:], json_files[1:]), start=1):
        env = tgt["environment"]
        if not _environments_equal(reference_env, env):
            print(
                f"error: mixed environments detected — cannot aggregate results "
                f"from different machines or build configurations.\n"
                f"  Reference ({reference_target}): {json.dumps(reference_env)}\n"
                f"  Conflicting ({tgt.get('target', path.stem)}): {json.dumps(env)}",
                file=sys.stderr,
            )
            return 1

    # Merge cases — retain all per-case fields, add "target" provenance.
    merged_cases: list[dict] = []
    for tgt, path in zip(targets, json_files):
        target_name = tgt.get("target", path.stem)
        for case in tgt["cases"]:
            merged_case = dict(case)
            merged_case["target"] = target_name
            merged_cases.append(merged_case)

    aggregate = {
        "schemaVersion": SUPPORTED_SCHEMA_VERSION,
        "generatedAtUtc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "environment": reference_env,
        "cases": merged_cases,
    }

    try:
        validate_results_document(
            aggregate,
            output,
            require_top_level_target=False,
            require_case_target=True,
        )
    except ValueError as exc:
        print(f"error: aggregate benchmark results are invalid: {exc}", file=sys.stderr)
        return 1

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(aggregate, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(
        f"collect_results: wrote {len(merged_cases)} cases from {len(targets)} targets "
        f"→ {output}"
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Merge per-target benchmark JSONs into one aggregate file.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )
    parser.add_argument(
        "--input-dir",
        required=True,
        type=Path,
        help="Directory containing <target>.json files produced by benchmark processes.",
    )
    parser.add_argument(
        "--output",
        required=True,
        type=Path,
        help="Path for the merged benchmark-results.json output file.",
    )
    parser.add_argument(
        "--expected-targets",
        nargs="+",
        default=None,
        help=(
            "Exact benchmark target names expected in --input-dir. "
            "Defaults to the current benchmark target set."
        ),
    )
    args = parser.parse_args(argv)

    if not args.input_dir.exists():
        print(f"error: input directory does not exist: {args.input_dir}", file=sys.stderr)
        return 1
    if not args.input_dir.is_dir():
        print(f"error: --input-dir is not a directory: {args.input_dir}", file=sys.stderr)
        return 1

    expected_targets = set(args.expected_targets) if args.expected_targets else set(DEFAULT_EXPECTED_TARGETS)
    return collect(args.input_dir, args.output, expected_targets=expected_targets)


if __name__ == "__main__":
    raise SystemExit(main())
