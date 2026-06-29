from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()
SCRIPT_PATH = REPO_ROOT / "tools" / "build_test" / "report_test_topology.py"


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def _run_report(root: Path, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(SCRIPT_PATH), "--root", str(root), "--format", "json", *args],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def test_report_test_topology_groups_targets_and_finds_unit_bundle_candidates(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "tests" / "unit" / "math" / "CMakeLists.txt",
        """
duct_add_gtest(duct_test_vec2
    SOURCES test_vec2.cpp
    LIBS duct_core
    LABELS unit
)
duct_add_gtest(duct_test_vec3
    SOURCES test_vec3.cpp
    LIBS duct_core
    LABELS "unit;math"
)
""".lstrip(),
    )
    _write(
        tmp_path / "tests" / "integration" / "rendering" / "CMakeLists.txt",
        """
duct_add_gtest(duct_test_vulkan_clear
    SOURCES test_vulkan_clear.cpp
    LIBS duct_rhi_vulkan
    LABELS "integration;vulkan;gpu;window"
)
""".lstrip(),
    )

    result = _run_report(tmp_path, "--min-bundle-targets", "2")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["schemaVersion"] == 1
    assert data["summary"]["totalTargets"] == 3
    assert data["summary"]["byCategory"] == {
        "benchmark": 0,
        "integration": 1,
        "other": 0,
        "unit": 2,
    }
    assert data["bundleCandidates"] == [
        {
            "category": "unit",
            "directory": "tests/unit/math",
            "labels": ["math", "unit"],
            "sourceCount": 2,
            "targetCount": 2,
            "targets": ["duct_test_vec2", "duct_test_vec3"],
        }
    ]


def test_report_test_topology_excludes_gpu_window_and_benchmark_groups(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "tests" / "unit" / "rendering" / "CMakeLists.txt",
        """
duct_add_gtest(duct_test_geometry
    SOURCES test_geometry.cpp
    LIBS duct_render_assets
    LABELS "unit;geometry"
)
duct_add_gtest(duct_test_geometry_golden
    SOURCES test_geometry_golden.cpp
    LIBS duct_render_assets
    LABELS "unit;gpu;geometry;golden"
)
""".lstrip(),
    )
    _write(
        tmp_path / "tests" / "benchmark" / "math" / "CMakeLists.txt",
        """
duct_add_gtest(duct_bench_vec3
    SOURCES bench_vec3.cpp
    LIBS duct_core
    LABELS benchmark
)
duct_add_gtest(duct_bench_mat4
    SOURCES bench_mat4.cpp
    LIBS duct_core
    LABELS benchmark
)
""".lstrip(),
    )

    result = _run_report(tmp_path, "--min-bundle-targets", "2")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["summary"]["byCategory"]["benchmark"] == 2
    assert data["summary"]["byCategory"]["unit"] == 2
    assert data["bundleCandidates"] == []


def test_report_test_topology_records_manual_ctest_entries(tmp_path: Path) -> None:
    _write(
        tmp_path / "tests" / "CMakeLists.txt",
        """
add_test(NAME duct_py_tools_tests
    COMMAND
        ${Python3_EXECUTABLE} -m pytest
        ${PROJECT_SOURCE_DIR}/tools/tests
        ${PROJECT_SOURCE_DIR}/tools/build_test/tests
        -q
)
set_tests_properties(duct_py_tools_tests PROPERTIES
    LABELS "unit;tools"
)
""".lstrip(),
    )

    result = _run_report(tmp_path)

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["summary"]["totalTargets"] == 1
    assert data["targets"] == [
        {
            "category": "unit",
            "directory": "tests",
            "labels": ["tools", "unit"],
            "libs": [],
            "path": "tests/CMakeLists.txt",
            "sourceCount": 0,
            "sources": [],
            "target": "duct_py_tools_tests",
            "type": "ctest",
        }
    ]
