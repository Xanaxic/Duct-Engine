"""collect_results.py — merge per-target benchmark JSONs into one aggregate file.

Usage:
    python tools/benchmark/collect_results.py \\
        --input-dir build/debug-nmake/benchmark-results \\
        --output    build/debug-nmake/benchmark-results.json

Input:  directory of <target>.json files, each produced by a benchmark process.
Output: single benchmark-results.json with all cases merged.

Schema contract (A1 → A2 hard input):
  - Each input file must have schemaVersion == 1.
  - All input files must share identical environment dicts; mixed environments → error exit.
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

SUPPORTED_SCHEMA_VERSION = 1


def _load_and_validate(path: Path) -> dict:
    """Load one per-target JSON and perform schema validation.

    Raises ValueError with a descriptive message on any problem.
    """
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise ValueError(f"{path}: invalid JSON — {exc}") from exc

    version = data.get("schemaVersion")
    if version is None:
        raise ValueError(f"{path}: missing 'schemaVersion' field")
    if not isinstance(version, int):
        raise ValueError(f"{path}: 'schemaVersion' must be an integer, got {type(version).__name__!r}")
    if version != SUPPORTED_SCHEMA_VERSION:
        raise ValueError(
            f"{path}: unsupported schemaVersion {version!r} "
            f"(expected {SUPPORTED_SCHEMA_VERSION}); "
            "re-run the benchmarks or update this aggregator"
        )

    if "environment" not in data:
        raise ValueError(f"{path}: missing 'environment' field")
    if "cases" not in data:
        raise ValueError(f"{path}: missing 'cases' field")
    if not isinstance(data["cases"], list):
        raise ValueError(f"{path}: 'cases' must be a list")

    return data


def _environments_equal(env_a: dict, env_b: dict) -> bool:
    """Return True iff two environment dicts are identical (key-for-key, value-for-value)."""
    return env_a == env_b


def collect(input_dir: Path, output: Path) -> int:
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
    args = parser.parse_args(argv)

    if not args.input_dir.exists():
        print(f"error: input directory does not exist: {args.input_dir}", file=sys.stderr)
        return 1
    if not args.input_dir.is_dir():
        print(f"error: --input-dir is not a directory: {args.input_dir}", file=sys.stderr)
        return 1

    return collect(args.input_dir, args.output)


if __name__ == "__main__":
    raise SystemExit(main())
