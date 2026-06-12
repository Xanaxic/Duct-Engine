"""Tests for tools/benchmark/compare_results.py and refresh_baseline.py

Covers:
- --gate red on regression
- --gate red on no matching baseline (whole key missing)
- --gate red on unmatched measured case (measured has / baseline lacks)
- --gate red on unmatched baseline case (baseline has / measured lacks)
- --trend-only exits 0 + skipped_no_matching_baseline when no baseline
- --trend-only exits 0 + lists unmatched in report (no red gate)
- per-case threshold override: wide case passes while narrow default fails
- refresh refuses cross-machine cpuBrandString mismatch without --force
- refresh --force allows cross-machine write
- refresh dry-run (no --confirm) → no file written
- --gate and --trend-only both absent → arg error exit
- compatibilityKey does not contain commit or cpuBrand
- regression ratio is relative, not absolute
"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

# Allow running from repo root or from tests directory
sys.path.insert(0, str(Path(__file__).parent.parent))

from fingerprint import derive_compatibility_key, get_case_threshold, get_default_threshold
from compare_results import compare, run as compare_run
from refresh_baseline import build_baseline_from_results, run as refresh_run, _git_dirty

# ---------------------------------------------------------------------------
# Shared fixtures / helpers
# ---------------------------------------------------------------------------

ENV = {
    "os": "windows",
    "arch": "x64",
    "compiler": "msvc",
    "compilerVersionMacro": "1943",
    "buildConfig": "Debug",
    "simd": "AVX2",
    "cpuFamily": "amd-zen4",
    "cpuBrand": "AMD Ryzen 7 7700 8-Core Processor",
}

COMPAT_KEY = "windows-msvc-Debug-amd-zen4-x64-AVX2"

ENV_OTHER_MACHINE = dict(ENV, cpuBrand="Intel Core i9-13900K")


def _make_case(
    name: str,
    group: str = "vec3",
    median_ns: float = 100.0,
) -> dict:
    return {
        "name": name,
        "group": group,
        "bestNsPerOp": median_ns * 0.95,
        "medianNsPerOp": median_ns,
        "worstNsPerOp": median_ns * 1.10,
        "opsPerSec": 1e9 / median_ns if median_ns > 0 else 0,
        "iterations": 1000000,
        "batchCount": 7,
        "warmupIterations": 100000,
        "checksum": 0.0,
        "target": "duct_bench_vec3",
    }


def _make_results_json(
    tmp_path: Path,
    cases: list[dict],
    env: dict = ENV,
    filename: str = "benchmark-results.json",
) -> Path:
    """Write a minimal valid A1 aggregate results JSON."""
    path = tmp_path / filename
    path.write_text(
        json.dumps(
            {
                "schemaVersion": 1,
                "generatedAtUtc": "2026-06-12T12:00:00Z",
                "environment": env,
                "cases": cases,
            },
            indent=2,
        ),
        encoding="utf-8",
    )
    return path


def _make_baseline(
    baseline_dir: Path,
    cases: dict,
    compat_key: str = COMPAT_KEY,
    cpu_brand: str = ENV["cpuBrand"],
    thresholds: dict | None = None,
    compiler_full_version: str | None = None,
) -> Path:
    """Write a minimal baseline JSON and return its path."""
    if thresholds is None:
        thresholds = {"default": 0.25}
    baseline = {
        "schemaVersion": 1,
        "compatibilityKey": compat_key,
        "metadata": {
            "cpuBrandString": cpu_brand,
            "generatedAtUtc": "2026-06-12T10:00:00Z",
        },
        "cases": cases,
        "thresholds": thresholds,
    }
    if compiler_full_version is not None:
        baseline["metadata"]["compilerFullVersion"] = compiler_full_version
    path = baseline_dir / f"{compat_key}.json"
    baseline_dir.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(baseline, indent=2), encoding="utf-8")
    return path


# ---------------------------------------------------------------------------
# fingerprint unit tests
# ---------------------------------------------------------------------------


def test_derive_compatibility_key_correct_format() -> None:
    key = derive_compatibility_key(ENV)
    assert key == COMPAT_KEY


def test_derive_compatibility_key_missing_field_raises() -> None:
    bad_env = dict(ENV)
    del bad_env["simd"]
    with pytest.raises(KeyError, match="A1 environment block"):
        derive_compatibility_key(bad_env)


def test_compatibility_key_does_not_contain_cpu_brand() -> None:
    key = derive_compatibility_key(ENV)
    assert "AMD Ryzen" not in key
    assert "7700" not in key


def test_compatibility_key_does_not_change_with_commit() -> None:
    # Commit is not a field in the environment — key must be stable.
    key1 = derive_compatibility_key(ENV)
    key2 = derive_compatibility_key(dict(ENV))  # identical env
    assert key1 == key2


# ---------------------------------------------------------------------------
# compare() unit tests (internal logic, no filesystem)
# ---------------------------------------------------------------------------


def _make_baseline_dict(cases: dict, thresholds: dict | None = None) -> dict:
    return {
        "compatibilityKey": COMPAT_KEY,
        "cases": cases,
        "thresholds": thresholds or {"default": 0.25},
    }


def test_compare_pass_no_regression() -> None:
    baseline_cases = {
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
    }
    measured = [_make_case("float3 dot", median_ns=105.0)]  # +5%, within 25%
    baseline = _make_baseline_dict(baseline_cases)
    result = compare(measured, baseline)
    assert result["passed"] is True
    assert len(result["exceededCases"]) == 0


def test_compare_fail_on_regression() -> None:
    baseline_cases = {
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
    }
    measured = [_make_case("float3 dot", median_ns=135.0)]  # +35%, exceeds 25%
    baseline = _make_baseline_dict(baseline_cases)
    result = compare(measured, baseline)
    assert result["passed"] is False
    assert len(result["exceededCases"]) == 1
    assert result["exceededCases"][0]["case"] == "vec3/float3 dot"


def test_compare_regression_ratio_is_relative_not_absolute() -> None:
    """Verify the ratio is (measured - baseline) / baseline, not absolute ns."""
    baseline_cases = {
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
    }
    # 126 ns = ratio 0.26 — just over 25% threshold
    measured = [_make_case("float3 dot", median_ns=126.0)]
    baseline = _make_baseline_dict(baseline_cases)
    result = compare(measured, baseline)
    exceeded = result["exceededCases"]
    assert len(exceeded) == 1
    assert abs(exceeded[0]["ratio"] - 0.26) < 0.001  # relative ratio
    # 124 ns = ratio 0.24 — just under 25% threshold
    measured2 = [_make_case("float3 dot", median_ns=124.0)]
    result2 = compare(measured2, baseline)
    assert len(result2["exceededCases"]) == 0


def test_compare_per_case_threshold_override() -> None:
    """A per-case override of 0.50 should allow +40% while default 0.10 would reject."""
    baseline_cases = {
        "mat4/mat4 inv": {"medianNsPerOp": 467.0, "sampleCount": 7, "warmupCount": 25000},
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
    }
    thresholds = {
        "default": 0.10,              # tight global default
        "perCase": {
            "mat4/mat4 inv": 0.50,    # wide override for noisy case
        },
    }
    baseline = _make_baseline_dict(baseline_cases, thresholds)

    measured = [
        _make_case("mat4 inv", group="mat4", median_ns=650.0),  # +39.2% — within 50% override
        _make_case("float3 dot", group="vec3", median_ns=115.0),  # +15% — exceeds 10% default
    ]
    result = compare(measured, baseline)

    exceeded = {r["case"] for r in result["exceededCases"]}
    assert "mat4/mat4 inv" not in exceeded, "per-case override 50% should pass +39%"
    assert "vec3/float3 dot" in exceeded, "global default 10% should fail +15%"


def test_compare_unmatched_measured_fails_gate() -> None:
    """Measured case not in baseline → unmatched, gate fails."""
    baseline_cases = {
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
    }
    measured = [
        _make_case("float3 dot", median_ns=100.0),
        _make_case("float3 NEW", median_ns=50.0),  # no baseline for this
    ]
    baseline = _make_baseline_dict(baseline_cases)
    result = compare(measured, baseline)
    assert "vec3/float3 NEW" in result["unmatchedMeasured"]
    assert result["passed"] is False


def test_compare_unmatched_baseline_fails_gate() -> None:
    """Baseline case not measured → unmatched, gate fails."""
    baseline_cases = {
        "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
        "vec3/float3 GONE": {"medianNsPerOp": 80.0, "sampleCount": 7, "warmupCount": 100000},
    }
    measured = [_make_case("float3 dot", median_ns=100.0)]
    baseline = _make_baseline_dict(baseline_cases)
    result = compare(measured, baseline)
    assert "vec3/float3 GONE" in result["unmatchedBaseline"]
    assert result["passed"] is False


# ---------------------------------------------------------------------------
# compare_run() integration tests (filesystem + exit code)
# ---------------------------------------------------------------------------


def test_gate_red_on_regression(tmp_path: Path) -> None:
    """--gate must return non-zero when a regression exceeds threshold."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        thresholds={"default": 0.25},
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot", median_ns=150.0)])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=output)
    assert rc != 0, "gate must fail (non-zero) on regression"
    report = json.loads(output.read_text())
    assert report["passed"] is False


def test_gate_red_no_matching_baseline(tmp_path: Path) -> None:
    """--gate with no baseline file for the compatibilityKey → non-zero exit."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    # No baseline file created for COMPAT_KEY
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=output)
    assert rc != 0, "gate must fail when no matching baseline exists"
    report = json.loads(output.read_text())
    assert report["comparisonStatus"] == "no_matching_baseline"
    assert report["passed"] is False


def test_gate_red_on_misnamed_baseline_with_report(tmp_path: Path) -> None:
    """A baseline file with the wrong compatibilityKey must fail without traceback."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        compat_key=COMPAT_KEY,
    )
    path = baseline_dir / f"{COMPAT_KEY}.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    data["compatibilityKey"] = "windows-msvc-Debug-wrong-x64-AVX2"
    path.write_text(json.dumps(data), encoding="utf-8")

    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=output)

    assert rc != 0
    report = json.loads(output.read_text(encoding="utf-8"))
    assert report["comparisonStatus"] == "baseline_load_error"
    assert report["passed"] is False


def test_gate_red_on_invalid_thresholds_with_report(tmp_path: Path) -> None:
    """Malformed baseline shape must fail through the controlled report path."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
    )
    path = baseline_dir / f"{COMPAT_KEY}.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    data["thresholds"] = []
    path.write_text(json.dumps(data), encoding="utf-8")

    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=output)

    assert rc != 0
    report = json.loads(output.read_text(encoding="utf-8"))
    assert report["comparisonStatus"] == "baseline_load_error"
    assert report["passed"] is False


def test_gate_red_on_invalid_threshold_value_with_report(tmp_path: Path) -> None:
    """Malformed threshold scalars must fail before compare float-casts them."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        thresholds={"default": "oops"},
    )

    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=output)

    assert rc != 0
    report = json.loads(output.read_text(encoding="utf-8"))
    assert report["comparisonStatus"] == "baseline_load_error"
    assert report["passed"] is False


def test_gate_red_on_malformed_aggregate_results(tmp_path: Path) -> None:
    """Malformed aggregate results must fail cleanly before comparison."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
    )
    case = _make_case("float3 dot")
    del case["group"]
    results = _make_results_json(tmp_path, [case])

    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=None)
    assert rc != 0


def test_gate_red_on_unmatched_measured(tmp_path: Path) -> None:
    """--gate must fail when measured has a case not in baseline."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
    )
    results = _make_results_json(tmp_path, [
        _make_case("float3 dot", median_ns=100.0),
        _make_case("float3 new_case", median_ns=50.0),  # not in baseline
    ])
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=None)
    assert rc != 0, "gate must fail when measured case has no baseline"


def test_gate_red_on_unmatched_baseline(tmp_path: Path) -> None:
    """--gate must fail when baseline has a case not measured."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={
            "vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000},
            "vec3/float3 REMOVED": {"medianNsPerOp": 80.0, "sampleCount": 7, "warmupCount": 100000},
        },
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot", median_ns=100.0)])
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=None)
    assert rc != 0, "gate must fail when baseline case is not measured"


def test_trend_only_skipped_when_no_baseline(tmp_path: Path) -> None:
    """--trend-only exits 0 and writes skipped_no_matching_baseline when no baseline exists."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="trend-only", output_path=output)
    assert rc == 0, "trend-only must exit 0 even with no baseline"
    report = json.loads(output.read_text())
    assert report["comparisonStatus"] == "skipped_no_matching_baseline"


def test_trend_only_unmatched_not_red(tmp_path: Path) -> None:
    """--trend-only with unmatched cases exits 0 but lists unmatchedMeasured."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
    )
    results = _make_results_json(tmp_path, [
        _make_case("float3 dot", median_ns=100.0),
        _make_case("float3 EXTRA", median_ns=50.0),
    ])
    output = tmp_path / "report.json"
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="trend-only", output_path=output)
    assert rc == 0, "trend-only must exit 0 even with unmatched"
    report = json.loads(output.read_text())
    assert "vec3/float3 EXTRA" in report.get("unmatchedMeasured", [])


def test_mode_absent_returns_error(tmp_path: Path) -> None:
    """Neither --gate nor --trend-only → arg error (argparse exits with code 2)."""
    import subprocess
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()

    result = subprocess.run(
        [
            sys.executable,
            str(Path(__file__).parent.parent / "compare_results.py"),
            "--results", str(results),
            "--baseline-dir", str(baseline_dir),
        ],
        capture_output=True,
        text=True,
    )
    assert result.returncode != 0, "must exit non-zero when neither --gate nor --trend-only given"


def test_gate_passes_when_within_threshold(tmp_path: Path) -> None:
    """--gate exits 0 when all cases are within threshold."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        thresholds={"default": 0.25},
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot", median_ns=115.0)])  # +15%
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=None)
    assert rc == 0, "gate must pass when regression is within threshold"


def test_per_case_threshold_override_in_gate(tmp_path: Path) -> None:
    """Per-case threshold override takes effect in gate mode."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={
            "mat4/mat4 inv": {"medianNsPerOp": 467.0, "sampleCount": 7, "warmupCount": 25000},
        },
        thresholds={
            "default": 0.10,
            "perCase": {"mat4/mat4 inv": 0.50},
        },
    )
    # +39% regression — would fail with 10% default but passes with 50% override
    results = _make_results_json(tmp_path, [_make_case("mat4 inv", group="mat4", median_ns=650.0)])
    rc = compare_run(results_path=results, baseline_dir=baseline_dir, mode="gate", output_path=None)
    assert rc == 0, "per-case override 50% must allow +39% regression"


# ---------------------------------------------------------------------------
# refresh_run() tests
# ---------------------------------------------------------------------------


def test_refresh_dry_run_no_file_written(tmp_path: Path) -> None:
    """Without --confirm, refresh is dry-run only — no file written."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=False,
        force=False,
    )
    assert rc == 0
    assert not (baseline_dir / f"{COMPAT_KEY}.json").exists(), "dry-run must not write any file"


def test_refresh_confirm_writes_file(tmp_path: Path) -> None:
    """With --confirm, refresh writes the baseline file."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )
    assert rc == 0
    assert (baseline_dir / f"{COMPAT_KEY}.json").exists(), "--confirm must write the baseline file"
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text())
    assert data["compatibilityKey"] == COMPAT_KEY


def test_refresh_preserves_existing_threshold_policy(tmp_path: Path) -> None:
    """Refreshing existing measurements must not erase tuned gate thresholds."""
    baseline_dir = tmp_path / "baselines"
    thresholds = {
        "default": 0.10,
        "perCase": {
            "mat4/mat4 inv": 0.50,
        },
    }
    _make_baseline(
        baseline_dir,
        cases={"mat4/mat4 inv": {"medianNsPerOp": 467.0, "sampleCount": 7, "warmupCount": 25000}},
        thresholds=thresholds,
    )
    results = _make_results_json(
        tmp_path,
        [_make_case("mat4 inv", group="mat4", median_ns=500.0)],
    )

    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )

    assert rc == 0
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text(encoding="utf-8"))
    assert data["thresholds"] == thresholds
    assert data["cases"]["mat4/mat4 inv"]["medianNsPerOp"] == 500.0


def test_refresh_preserves_existing_compiler_full_version(tmp_path: Path) -> None:
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={
            "vec3/float3 dot": {
                "medianNsPerOp": 100.0,
                "sampleCount": 7,
                "warmupCount": 100000,
            }
        },
        compiler_full_version="MSVC 19.43.34808",
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])

    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )

    assert rc == 0
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text(encoding="utf-8"))
    assert data["metadata"]["compilerFullVersion"] == "MSVC 19.43.34808"


def test_refresh_malformed_existing_baseline_fails(tmp_path: Path) -> None:
    """Malformed existing baseline must be an explicit refresh failure."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    (baseline_dir / f"{COMPAT_KEY}.json").write_text("{not valid json", encoding="utf-8")
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])

    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )

    assert rc != 0


def test_refresh_invalid_existing_threshold_fails(tmp_path: Path) -> None:
    """Refresh must not preserve malformed threshold scalars."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        thresholds={"default": "oops"},
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot")])

    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )

    assert rc != 0


def test_refresh_malformed_aggregate_results_fails(tmp_path: Path) -> None:
    """Refresh must reject malformed aggregate case metadata before indexing it."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    case = _make_case("float3 dot")
    del case["warmupIterations"]
    results = _make_results_json(tmp_path, [case])

    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )

    assert rc != 0


def test_refresh_refuses_cross_machine_without_force(tmp_path: Path) -> None:
    """Refresh refuses when existing baseline was generated on a different machine."""
    baseline_dir = tmp_path / "baselines"
    # Write existing baseline attributed to a different machine
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        cpu_brand="Intel Core i9-13900K",  # different machine
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot")], env=ENV)
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )
    assert rc != 0, "refresh must refuse cross-machine write without --force"


def test_refresh_force_allows_cross_machine(tmp_path: Path) -> None:
    """--force allows overwriting a baseline from a different machine."""
    baseline_dir = tmp_path / "baselines"
    _make_baseline(
        baseline_dir,
        cases={"vec3/float3 dot": {"medianNsPerOp": 100.0, "sampleCount": 7, "warmupCount": 100000}},
        cpu_brand="Intel Core i9-13900K",
    )
    results = _make_results_json(tmp_path, [_make_case("float3 dot")], env=ENV)
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=True,
    )
    assert rc == 0, "--force should allow cross-machine refresh"
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text())
    assert data["metadata"]["cpuBrandString"] == ENV["cpuBrand"]


def test_refresh_baseline_cases_match_measured(tmp_path: Path) -> None:
    """Refreshed baseline must contain all measured cases with correct keys."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    cases = [
        _make_case("float3 dot", group="vec3", median_ns=45.0),
        _make_case("mat4*mat4", group="mat4", median_ns=63.0),
    ]
    results = _make_results_json(tmp_path, cases)
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )
    assert rc == 0
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text())
    assert "vec3/float3 dot" in data["cases"]
    assert "mat4/mat4*mat4" in data["cases"]
    assert data["cases"]["vec3/float3 dot"]["medianNsPerOp"] == 45.0


def test_refresh_preserves_per_case_sample_counts(tmp_path: Path) -> None:
    """Refreshed baseline per-case sampleCount/warmupCount must come from A1 batchCount/warmupIterations."""
    baseline_dir = tmp_path / "baselines"
    baseline_dir.mkdir()
    case = {
        "name": "float3 dot",
        "group": "vec3",
        "bestNsPerOp": 44.0,
        "medianNsPerOp": 45.0,
        "worstNsPerOp": 47.0,
        "opsPerSec": 22222222.0,
        "iterations": 1000000,
        "batchCount": 7,
        "warmupIterations": 100000,
        "checksum": 0.0,
        "target": "duct_bench_vec3",
    }
    results = _make_results_json(tmp_path, [case])
    rc = refresh_run(
        results_path=results,
        baseline_dir=baseline_dir,
        confirm=True,
        force=False,
    )
    assert rc == 0
    data = json.loads((baseline_dir / f"{COMPAT_KEY}.json").read_text())
    case_data = data["cases"]["vec3/float3 dot"]
    assert case_data["sampleCount"] == 7, "sampleCount must come from A1 batchCount"
    assert case_data["warmupCount"] == 100000, "warmupCount must come from A1 warmupIterations"


def test_git_dirty_ignores_untracked_and_output_path(tmp_path: Path) -> None:
    repo = tmp_path / "repo"
    repo.mkdir()
    subprocess.run(["git", "init"], cwd=repo, check=True, capture_output=True, text=True)

    (repo / "scratch.tmp").write_text("scratch", encoding="utf-8")
    assert _git_dirty(repo) is False

    output_path = repo / "baseline.json"
    output_path.write_text("{}", encoding="utf-8")
    subprocess.run(
        ["git", "add", "baseline.json"],
        cwd=repo,
        check=True,
        capture_output=True,
        text=True,
    )
    assert _git_dirty(repo, ignored_paths=(output_path,)) is False

    source_path = repo / "refresh_baseline.py"
    source_path.write_text("print('changed')\n", encoding="utf-8")
    subprocess.run(
        ["git", "add", "refresh_baseline.py"],
        cwd=repo,
        check=True,
        capture_output=True,
        text=True,
    )
    assert _git_dirty(repo, ignored_paths=(output_path,)) is True


# ---------------------------------------------------------------------------
# build_baseline_from_results unit test
# ---------------------------------------------------------------------------


def test_build_baseline_from_results_structure() -> None:
    """build_baseline_from_results must produce a correctly structured baseline dict."""
    results = {
        "environment": ENV,
        "cases": [_make_case("float3 dot", median_ns=45.0)],
    }
    baseline = build_baseline_from_results(results)
    assert baseline["schemaVersion"] == 1
    assert baseline["compatibilityKey"] == COMPAT_KEY
    assert "vec3/float3 dot" in baseline["cases"]
    assert "thresholds" in baseline
    assert baseline["thresholds"]["default"] == get_default_threshold("Debug")
    # metadata must NOT pollute compatibilityKey
    assert "cpuBrand" not in baseline["compatibilityKey"]
    assert "AMD" not in baseline["compatibilityKey"]


def test_default_threshold_debug_vs_release() -> None:
    assert get_default_threshold("Debug") == 0.25
    assert get_default_threshold("Release") == 0.10
    assert get_default_threshold("RelWithDebInfo") == 0.25  # not Release → wide
