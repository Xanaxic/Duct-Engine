from __future__ import annotations

import json
import shutil
import subprocess
from pathlib import Path

import pytest


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()
BUILD_TEST_DIR = REPO_ROOT / "tools" / "build_test"
SCRIPT_PATH = BUILD_TEST_DIR / "profile_build.ps1"


def _powershell() -> str | None:
    return shutil.which("pwsh") or shutil.which("powershell")


def test_build_test_tools_are_grouped_under_tools_build_test() -> None:
    expected_tools = [
        "audit_build_graph.py",
        "profile_build.ps1",
        "report_test_topology.py",
    ]

    for tool_name in expected_tools:
        assert (BUILD_TEST_DIR / tool_name).is_file()
        assert not (REPO_ROOT / "tools" / tool_name).exists()


def test_profile_build_defaults_to_msvc_ninja_and_writes_phase_json(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise profile_build.ps1")

    output_dir = tmp_path / "profile"
    result = subprocess.run(
        [
            shell,
            "-NoProfile",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(SCRIPT_PATH),
            "-PlanOnly",
            "-OutputDirectory",
            str(output_dir),
        ],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    profiles = sorted(output_dir.glob("*.json"))
    assert len(profiles) == 1

    data = json.loads(profiles[0].read_text(encoding="utf-8"))
    assert data["schemaVersion"] == 1
    assert data["planOnly"] is True
    assert data["preset"] == "debug-msvc-vcpkg-ninja"
    assert data["buildPreset"] == "debug-msvc-vcpkg-ninja"
    assert data["testPreset"] == "debug-msvc-ninja-no-benchmark"

    phases = data["phases"]
    assert [phase["name"] for phase in phases] == [
        "dependency-bootstrap",
        "configure",
        "build",
        "ctest-discovery",
        "ctest",
    ]
    assert all(phase["status"] == "planned" for phase in phases)
    assert all(phase["exitCode"] is None for phase in phases)
    assert all(phase["elapsedMilliseconds"] is None for phase in phases)
    assert all("command" in phase and phase["command"] for phase in phases)


def test_profile_build_plan_only_supports_targeted_build(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise profile_build.ps1")

    output_dir = tmp_path / "profile-target"
    result = subprocess.run(
        [
            shell,
            "-NoProfile",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(SCRIPT_PATH),
            "-Preset",
            "debug-msvc-vcpkg-ninja",
            "-BuildTarget",
            "duct_test_vec3",
            "-PlanOnly",
            "-OutputDirectory",
            str(output_dir),
        ],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    profiles = sorted(output_dir.glob("*.json"))
    assert len(profiles) == 1

    data = json.loads(profiles[0].read_text(encoding="utf-8"))
    assert data["buildTarget"] == "duct_test_vec3"

    phases = data["phases"]
    assert [phase["name"] for phase in phases] == [
        "dependency-bootstrap",
        "configure",
        "targeted-build",
        "ctest-discovery",
        "ctest",
    ]
    build_phase = phases[2]
    assert "--target" in build_phase["command"]
    assert "duct_test_vec3" in build_phase["command"]


def test_profile_build_maps_msvc_ninja_to_matching_test_preset(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise profile_build.ps1")

    output_dir = tmp_path / "profile-msvc-ninja"
    result = subprocess.run(
        [
            shell,
            "-NoProfile",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(SCRIPT_PATH),
            "-Preset",
            "debug-msvc-vcpkg-ninja",
            "-BuildTarget",
            "duct_test_vec3",
            "-PlanOnly",
            "-OutputDirectory",
            str(output_dir),
        ],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    profiles = sorted(output_dir.glob("*.json"))
    assert len(profiles) == 1

    data = json.loads(profiles[0].read_text(encoding="utf-8"))
    assert data["preset"] == "debug-msvc-vcpkg-ninja"
    assert data["buildPreset"] == "debug-msvc-vcpkg-ninja"
    assert data["testPreset"] == "debug-msvc-ninja-no-benchmark"


def test_profile_build_maps_msvc_ninja_gpu_to_canonical_gpu_test_preset(
    tmp_path: Path,
) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise profile_build.ps1")

    output_dir = tmp_path / "profile-msvc-ninja-gpu"
    result = subprocess.run(
        [
            shell,
            "-NoProfile",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(SCRIPT_PATH),
            "-Preset",
            "debug-msvc-vcpkg-ninja-gpu",
            "-PlanOnly",
            "-OutputDirectory",
            str(output_dir),
        ],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    profiles = sorted(output_dir.glob("*.json"))
    assert len(profiles) == 1

    data = json.loads(profiles[0].read_text(encoding="utf-8"))
    assert data["preset"] == "debug-msvc-vcpkg-ninja-gpu"
    assert data["buildPreset"] == "debug-msvc-vcpkg-ninja-gpu"
    assert data["testPreset"] == "debug-gpu"


def test_profile_build_phase_exit_is_not_captured_from_stdout_pipeline() -> None:
    text = SCRIPT_PATH.read_text(encoding="utf-8")

    assert "$phaseExit = Invoke-Phase" not in text
    assert "Invoke-Phase -Phase $phase" in text
    assert "$phase.exitCode" in text
    assert "if ($null -eq $phase.exitCode)" in text
    assert "return $exitCode" not in text
