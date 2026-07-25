"""compare_results.py — benchmark regression gate and trend-only comparison.

Usage (gate — local baseline machine):
    python tools/benchmark/compare_results.py --gate \\
        --results  build/debug-msvc-ninja/benchmark-results.json \\
        --baseline-dir docs/reference/benchmark/baselines \\
        [--output compare-report.json]

Usage (trend — CI / non-baseline machine):
    python tools/benchmark/compare_results.py --trend-only \\
        --results  build/debug-msvc-ninja/benchmark-results.json \\
        --baseline-dir docs/reference/benchmark/baselines \\
        [--output compare-report.json]

Exit codes (§5.2, A3 contract):
    0   — gate passed, or trend-only completed (including skipped_no_matching_baseline).
    1   — gate: regression detected, no matching baseline, corrupt input, or arg error.

ANTI-SHORTCUT:
  --gate with no matching baseline → non-zero exit, never silently passes.
  --trend-only with no baseline   → exit 0 but writes comparisonStatus:
      "skipped_no_matching_baseline" — never silently drops the finding.
  Exactly one of --gate / --trend-only is required; neither → arg error (exit 1).
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# Allow running as a script from any cwd (tools/benchmark is not a package).
sys.path.insert(0, str(Path(__file__).parent))
from fingerprint import (
    derive_compatibility_key,
    get_case_threshold,
    get_default_threshold,
    load_baseline,
    validate_results_document,
)

# ---------------------------------------------------------------------------
# Core comparison logic
# ---------------------------------------------------------------------------


def _build_measured_index(cases: list[dict]) -> dict[str, dict]:
    """Return {group/name → case_dict} for all measured cases."""
    index: dict[str, dict] = {}
    for case in cases:
        key = f"{case['group']}/{case['name']}"
        index[key] = case
    return index


def _build_baseline_index(cases: dict) -> dict[str, dict]:
    """Return the baseline cases dict (already keyed by group/name)."""
    return dict(cases)


def compare(
    measured_cases: list[dict],
    baseline: dict,
) -> dict:
    """Compare measured cases against baseline; return a comparison result dict.

    The result dict contains:
      - regressions: list of per-case dicts with ratio/threshold/exceeded
      - unmatchedMeasured: case keys in measured but not in baseline
      - unmatchedBaseline: case keys in baseline but not in measured
      - passed: bool (True only when no regressions and no unmatched cases)
    """
    measured_idx = _build_measured_index(measured_cases)
    baseline_cases: dict[str, dict] = baseline.get("cases", {})
    thresholds: dict = baseline.get("thresholds", {})

    # Compute effective default threshold from baseline thresholds dict.
    # The baseline file always carries an explicit default (written at refresh
    # time), so this is authoritative.  Fall back to get_default_threshold only
    # when the baseline lacks a 'default' entry (shouldn't happen with A2-
    # generated files, but is a safe guard against hand-crafted files).
    build_config = baseline.get("compatibilityKey", "").split("-")[2] if "-" in baseline.get("compatibilityKey", "") else "Debug"
    effective_default = float(thresholds.get("default", get_default_threshold(build_config)))
    thresholds_with_default = dict(thresholds)
    thresholds_with_default.setdefault("default", effective_default)

    unmatched_measured: list[str] = []
    unmatched_baseline: list[str] = []
    regressions: list[dict] = []

    # Check each measured case against baseline
    for case_key, measured_case in measured_idx.items():
        if case_key not in baseline_cases:
            unmatched_measured.append(case_key)
            continue
        baseline_case = baseline_cases[case_key]
        baseline_median = float(baseline_case["medianNsPerOp"])
        measured_median = float(measured_case["medianNsPerOp"])
        threshold = get_case_threshold(case_key, thresholds_with_default)

        if baseline_median <= 0:
            # Degenerate baseline value — treat as unmatched rather than divide by zero
            unmatched_baseline.append(case_key)
            continue

        ratio = (measured_median - baseline_median) / baseline_median
        exceeded = ratio > threshold
        regressions.append({
            "case": case_key,
            "baseline": baseline_median,
            "measured": measured_median,
            "ratio": round(ratio, 6),
            "threshold": threshold,
            "exceeded": exceeded,
        })

    # Baseline cases not present in measured
    for case_key in baseline_cases:
        if case_key not in measured_idx:
            unmatched_baseline.append(case_key)

    exceeded_cases = [r for r in regressions if r["exceeded"]]
    passed = (len(exceeded_cases) == 0
              and len(unmatched_measured) == 0
              and len(unmatched_baseline) == 0)

    return {
        "regressions": regressions,
        "exceededCases": exceeded_cases,
        "unmatchedMeasured": unmatched_measured,
        "unmatchedBaseline": unmatched_baseline,
        "passed": passed,
    }


# ---------------------------------------------------------------------------
# Main entry point
# ---------------------------------------------------------------------------


def run(
    *,
    results_path: Path,
    baseline_dir: Path,
    mode: str,
    output_path: Path | None,
) -> int:
    """Execute compare logic; return exit code (0=pass, 1=fail)."""

    # Load measured results (A1 aggregated JSON)
    try:
        results_raw = json.loads(results_path.read_text(encoding="utf-8"))
        results_raw = validate_results_document(
            results_raw,
            results_path,
            require_top_level_target=False,
            require_case_target=True,
        )
    except Exception as exc:
        print(f"error: failed to read or validate results file {results_path}: {exc}", file=sys.stderr)
        return 1

    environment = results_raw["environment"]
    cases = results_raw["cases"]

    # Derive compatibilityKey — fails fast if A1 environment is incomplete (A1 bug)
    try:
        compat_key = derive_compatibility_key(environment)
    except KeyError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    # Look up baseline. Corrupt or misnamed baselines are explicit gate failures,
    # not Python tracebacks.
    try:
        baseline = load_baseline(baseline_dir, compat_key)
    except Exception as exc:
        print(
            f"error: failed to load baseline for key '{compat_key}': {exc}",
            file=sys.stderr,
        )
        report = {
            "compatibilityKey": compat_key,
            "mode": mode,
            "comparisonStatus": "baseline_load_error",
            "passed": False,
            "error": str(exc),
        }
        if output_path:
            _write_report(output_path, report)
        return 1

    if baseline is None:
        # NO MATCHING BASELINE — behavior is mode-dependent (§5.1, guardrail 1)
        if mode == "gate":
            print(
                f"❌ GATE FAILED: no compatible baseline for key '{compat_key}'.\n"
                f"   Baseline file expected at: {baseline_dir / (compat_key + '.json')}\n"
                "   Action required: create/refresh baseline using refresh_baseline.py.",
                file=sys.stderr,
            )
            report = {
                "compatibilityKey": compat_key,
                "mode": mode,
                "comparisonStatus": "no_matching_baseline",
                "passed": False,
            }
            if output_path:
                _write_report(output_path, report)
            return 1
        else:  # trend-only
            print(
                f"[trend-only] No baseline for key '{compat_key}' — "
                "skipping comparison (comparisonStatus: skipped_no_matching_baseline)."
            )
            report = {
                "compatibilityKey": compat_key,
                "mode": mode,
                "comparisonStatus": "skipped_no_matching_baseline",
                "passed": True,
            }
            if output_path:
                _write_report(output_path, report)
            return 0

    # Baseline found — run comparison
    result = compare(cases, baseline)

    passed = result["passed"]
    exceeded = result["exceededCases"]
    unmatched_measured = result["unmatchedMeasured"]
    unmatched_baseline = result["unmatchedBaseline"]

    # Build output report
    report = {
        "compatibilityKey": compat_key,
        "mode": mode,
        "comparisonStatus": "compared",
        "regressions": result["regressions"],
        "passed": passed,
    }
    if unmatched_measured:
        report["unmatchedMeasured"] = unmatched_measured
    if unmatched_baseline:
        report["unmatchedBaseline"] = unmatched_baseline

    if output_path:
        _write_report(output_path, report)

    if mode == "gate":
        if not passed:
            # Print all failure reasons
            if exceeded:
                print(f"❌ GATE FAILED: {len(exceeded)} regression(s) exceeded threshold:")
                for r in exceeded:
                    print(
                        f"   {r['case']}: measured={r['measured']:.3f}ns "
                        f"baseline={r['baseline']:.3f}ns "
                        f"ratio={r['ratio']:+.1%} > threshold={r['threshold']:.0%}"
                    )
            if unmatched_measured:
                print(
                    f"❌ GATE FAILED: {len(unmatched_measured)} measured case(s) have no baseline "
                    "(unprotected — add to baseline via refresh or mark optional):"
                )
                for k in unmatched_measured:
                    print(f"   no baseline for case: {k}")
            if unmatched_baseline:
                print(
                    f"❌ GATE FAILED: {len(unmatched_baseline)} baseline case(s) not measured "
                    "(baseline may be stale or case was removed):"
                )
                for k in unmatched_baseline:
                    print(f"   baseline case not measured: {k}")
            return 1
        else:
            print(
                f"✅ GATE PASSED: {len(result['regressions'])} case(s) compared, "
                "all within threshold."
            )
            return 0
    else:  # trend-only
        if not passed:
            print(
                f"[trend-only] Regressions detected ({len(exceeded)} exceeded, "
                f"{len(unmatched_measured)} unmatched-measured, "
                f"{len(unmatched_baseline)} unmatched-baseline) — recorded in report."
            )
        else:
            print(
                f"[trend-only] {len(result['regressions'])} case(s) compared, "
                "all within threshold."
            )
        return 0


def _write_report(path: Path, report: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"compare_results: report written to {path}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Benchmark regression gate and trend-only comparison.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )

    mode_group = parser.add_mutually_exclusive_group()
    mode_group.add_argument(
        "--gate",
        dest="mode",
        action="store_const",
        const="gate",
        help="Gate mode: fail (non-zero exit) if regression or no matching baseline.",
    )
    mode_group.add_argument(
        "--trend-only",
        dest="mode",
        action="store_const",
        const="trend-only",
        help=(
            "Trend-only mode: always exit 0; "
            "write comparisonStatus:skipped_no_matching_baseline if no baseline."
        ),
    )

    parser.add_argument(
        "--results",
        required=True,
        type=Path,
        help="Path to A1 aggregated benchmark-results.json.",
    )
    parser.add_argument(
        "--baseline-dir",
        required=True,
        type=Path,
        help="Directory containing <compatibilityKey>.json baseline files.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Optional path to write the JSON comparison report.",
    )

    args = parser.parse_args(argv)

    # --gate XOR --trend-only is required; neither → arg error (guardrail, §5.1)
    if args.mode is None:
        parser.error(
            "Exactly one of --gate or --trend-only is required. "
            "Neither was provided. "
            "Refusing to default — an unspecified mode would silently disable the gate."
        )

    if not args.results.exists():
        print(f"error: results file does not exist: {args.results}", file=sys.stderr)
        return 1
    if not args.baseline_dir.exists():
        print(
            f"error: baseline directory does not exist: {args.baseline_dir}",
            file=sys.stderr,
        )
        return 1

    return run(
        results_path=args.results,
        baseline_dir=args.baseline_dir,
        mode=args.mode,
        output_path=args.output,
    )


if __name__ == "__main__":
    raise SystemExit(main())
