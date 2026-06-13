"""Tests for tools/benchmark/collect_results.py"""
from __future__ import annotations

import json
import sys
from pathlib import Path

import pytest

# Allow running from repo root or from this directory
sys.path.insert(0, str(Path(__file__).parent.parent))

from collect_results import collect, DEFAULT_EXPECTED_TARGETS, SUPPORTED_SCHEMA_VERSION

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

ENV_A = {
    "os": "windows",
    "arch": "x64",
    "compiler": "msvc",
    "compilerVersionMacro": "1943",
    "buildConfig": "Debug",
    "simd": "AVX2",
    "cpuFamily": "amd-zen4",
    "cpuBrand": "AMD Ryzen 7 7700 8-Core Processor",
}

ENV_B = dict(ENV_A, simd="SSE4_1")  # differs from ENV_A — simulates different machine


def _make_target_json(path: Path, target: str, cases: list[dict], env: dict = ENV_A) -> None:
    """Write a minimal valid per-target JSON to path."""
    path.write_text(
        json.dumps(
            {
                "schemaVersion": SUPPORTED_SCHEMA_VERSION,
                "target": target,
                "generatedAtUtc": "2026-06-12T10:00:00Z",
                "environment": env,
                "cases": cases,
            },
            indent=2,
        ),
        encoding="utf-8",
    )


def _case(name: str, group: str = "test") -> dict:
    return {
        "name": name,
        "group": group,
        "bestNsPerOp": 10.0,
        "medianNsPerOp": 11.0,
        "worstNsPerOp": 12.0,
        "opsPerSec": 90909090.9,
        "iterations": 1000,
        "batchCount": 7,
        "warmupIterations": 100,
        "checksum": 3.14159,
    }


# ---------------------------------------------------------------------------
# Happy-path tests
# ---------------------------------------------------------------------------


def test_two_targets_merge_cases(tmp_path: Path) -> None:
    """Two valid per-target JSONs → merged output has sum of all cases."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()

    _make_target_json(input_dir / "duct_bench_vec3.json", "duct_bench_vec3",
                      [_case("float3 dot"), _case("float3 cross")])
    _make_target_json(input_dir / "duct_bench_mat4.json", "duct_bench_mat4",
                      [_case("mat4*mat4"), _case("mat4*vec4"), _case("mat4 det")])

    output = tmp_path / "benchmark-results.json"
    rc = collect(input_dir, output)

    assert rc == 0, "collect should succeed"
    assert output.exists(), "output file must be created"

    data = json.loads(output.read_text(encoding="utf-8"))
    assert data["schemaVersion"] == SUPPORTED_SCHEMA_VERSION
    assert len(data["cases"]) == 5, "2 + 3 = 5 cases total"


def test_default_expected_targets_include_core_memory_allocator() -> None:
    assert "duct_bench_core_memory_allocator" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_memory_scratch_allocator" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_memory_allocator_adapter" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_config_cvar_snapshot" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_hash_string_id" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_identity_generational_pool" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_io_vfs" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_log" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_reflection_metadata" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_core_time" in DEFAULT_EXPECTED_TARGETS
    assert "duct_bench_serialization_reflection_marshal" in DEFAULT_EXPECTED_TARGETS


def test_schema_version_is_preserved(tmp_path: Path) -> None:
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "bench_a.json", "bench_a", [_case("x")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc == 0

    data = json.loads(output.read_text(encoding="utf-8"))
    assert data["schemaVersion"] == SUPPORTED_SCHEMA_VERSION


def test_consistent_environment_passes(tmp_path: Path) -> None:
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "a.json", "a", [_case("x")], env=ENV_A)
    _make_target_json(input_dir / "b.json", "b", [_case("y")], env=ENV_A)

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc == 0

    data = json.loads(output.read_text(encoding="utf-8"))
    assert data["environment"] == ENV_A


def test_cases_retain_per_case_fields(tmp_path: Path) -> None:
    """Output cases must preserve batchCount, warmupIterations, iterations."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "bench.json", "bench", [_case("x")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc == 0

    data = json.loads(output.read_text(encoding="utf-8"))
    c = data["cases"][0]
    assert c["batchCount"] == 7
    assert c["warmupIterations"] == 100
    assert c["iterations"] == 1000


def test_target_provenance_added_to_cases(tmp_path: Path) -> None:
    """Each case in the merged output must carry a 'target' field."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "duct_bench_vec3.json", "duct_bench_vec3", [_case("dot")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc == 0

    data = json.loads(output.read_text(encoding="utf-8"))
    assert data["cases"][0]["target"] == "duct_bench_vec3"


# ---------------------------------------------------------------------------
# Error-path tests
# ---------------------------------------------------------------------------


def test_empty_directory_fails(tmp_path: Path) -> None:
    """No JSON files in input_dir → non-zero exit."""
    input_dir = tmp_path / "empty"
    input_dir.mkdir()
    output = tmp_path / "out.json"

    rc = collect(input_dir, output)
    assert rc != 0, "must fail on empty directory"
    assert not output.exists(), "must not write output on failure"


def test_mixed_environment_fails(tmp_path: Path) -> None:
    """Files with differing environments → non-zero exit."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "a.json", "a", [_case("x")], env=ENV_A)
    _make_target_json(input_dir / "b.json", "b", [_case("y")], env=ENV_B)

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0, "must fail on mixed environments"


def test_bad_schema_version_fails(tmp_path: Path) -> None:
    """File with unsupported schemaVersion → non-zero exit."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    bad = {"schemaVersion": 99, "target": "x", "environment": ENV_A, "cases": [_case("x")]}
    (input_dir / "bad.json").write_text(json.dumps(bad), encoding="utf-8")

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0, "must fail on unknown schemaVersion"


def test_missing_schema_version_fails(tmp_path: Path) -> None:
    """File with no schemaVersion field → non-zero exit."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    bad = {"target": "x", "environment": ENV_A, "cases": [_case("x")]}
    (input_dir / "bad.json").write_text(json.dumps(bad), encoding="utf-8")

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0


def test_invalid_json_fails(tmp_path: Path) -> None:
    """Malformed JSON file → non-zero exit."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    (input_dir / "broken.json").write_text("{not valid json", encoding="utf-8")

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0


def test_non_object_json_fails(tmp_path: Path) -> None:
    """A JSON array is not a valid per-target result document."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    (input_dir / "array.json").write_text("[]", encoding="utf-8")

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0


def test_missing_case_group_fails(tmp_path: Path) -> None:
    """Required per-case fields must be present before aggregation."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    case = _case("x")
    del case["group"]
    _make_target_json(input_dir / "bench.json", "bench", [case])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0


def test_duplicate_case_key_fails(tmp_path: Path) -> None:
    """Duplicate group/name across targets would overwrite in baseline comparison."""
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "bench_a.json", "bench_a", [_case("x", group="dup")])
    _make_target_json(input_dir / "bench_b.json", "bench_b", [_case("x", group="dup")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output)
    assert rc != 0


def test_expected_targets_missing_fails(tmp_path: Path) -> None:
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "bench_a.json", "bench_a", [_case("x")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output, expected_targets={"bench_a", "bench_b"})
    assert rc != 0


def test_expected_targets_unexpected_fails(tmp_path: Path) -> None:
    input_dir = tmp_path / "results"
    input_dir.mkdir()
    _make_target_json(input_dir / "bench_a.json", "bench_a", [_case("x")])
    _make_target_json(input_dir / "bench_stale.json", "bench_stale", [_case("stale")])

    output = tmp_path / "out.json"
    rc = collect(input_dir, output, expected_targets={"bench_a"})
    assert rc != 0
