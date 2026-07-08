from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()
LAUNCHER_SCRIPT = REPO_ROOT / "cmake" / "run_with_test_runtime_path.cmake"


def _cmake_version() -> tuple[int, int]:
    result = subprocess.run(
        ["cmake", "--version"],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if result.returncode != 0:
        return (0, 0)
    match = re.search(r"cmake version\s+(\d+)\.(\d+)", result.stdout)
    if match is None:
        return (0, 0)
    return (int(match.group(1)), int(match.group(2)))


def test_runtime_path_launcher_prepends_path_and_forwards_arguments(tmp_path: Path) -> None:
    runtime_dir = tmp_path / "runtime dlls"
    runtime_dir.mkdir()

    probe = (
        "import os, sys; "
        "paths = os.environ['PATH'].split(os.pathsep); "
        "sys.exit(0 if paths[0] == sys.argv[1] and sys.argv[2] == 'forwarded' else 7)"
    )
    result = subprocess.run(
        [
            "cmake",
            f"-DDUCT_TEST_RUNTIME_PATH_0={runtime_dir}",
            "-P",
            str(LAUNCHER_SCRIPT),
            "--",
            sys.executable,
            "-c",
            probe,
            str(runtime_dir),
            "forwarded",
        ],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr


def test_duct_add_gtest_uses_test_runtime_launcher_by_default() -> None:
    tests_cmake = (REPO_ROOT / "cmake" / "DuctTests.cmake").read_text(encoding="utf-8")

    assert "DUCT_COPY_TEST_RUNTIME_DLLS" in tests_cmake
    assert "duct_configure_test_runtime_dlls(${target_name})" in tests_cmake
    assert "duct_copy_runtime_dlls(${target_name})" in tests_cmake
    assert tests_cmake.index("DUCT_COPY_TEST_RUNTIME_DLLS") < tests_cmake.index(
        "duct_copy_runtime_dlls(${target_name})"
    )


def test_manual_compatibility_ctest_entries_use_runtime_launcher_helper() -> None:
    tests_cmake = (REPO_ROOT / "cmake" / "DuctTests.cmake").read_text(encoding="utf-8")
    resource_cmake = (REPO_ROOT / "tests" / "unit" / "resource" / "CMakeLists.txt").read_text(
        encoding="utf-8"
    )

    assert "function(duct_add_runtime_test" in tests_cmake
    assert "duct_add_runtime_test(duct_test_mesh_resource duct_test_mesh" in resource_cmake
    assert "duct_add_runtime_test(duct_test_material_golden duct_test_material_golden" in resource_cmake
    assert "COMMAND $<TARGET_FILE:" not in resource_cmake


def test_duct_runtime_dlls_configures_test_launcher_property(tmp_path: Path) -> None:
    if os.name != "nt":
        pytest.skip("duct_configure_test_runtime_dlls uses TEST_LAUNCHER only on Windows")
    if _cmake_version() < (3, 29):
        pytest.skip("CMake 3.29 or newer is required for TEST_LAUNCHER")
    if shutil.which("ninja") is None:
        pytest.skip("Ninja is required for the CMake launcher smoke test")

    source_dir = tmp_path / "src"
    build_dir = tmp_path / "build"
    source_dir.mkdir()
    (source_dir / "CMakeLists.txt").write_text(
        f"""
cmake_minimum_required(VERSION 3.29)
project(RuntimeDllLauncherSmoke LANGUAGES NONE)
include("{(REPO_ROOT / "cmake" / "DuctRuntimeDlls.cmake").as_posix()}")
add_executable(sample_test IMPORTED GLOBAL)
set_property(TARGET sample_test PROPERTY IMPORTED_LOCATION
    "${{CMAKE_BINARY_DIR}}/sample_test.exe")
duct_configure_test_runtime_dlls(sample_test)
get_property(_launcher TARGET sample_test PROPERTY TEST_LAUNCHER)
if(NOT _launcher MATCHES "run_with_test_runtime_path.cmake")
    message(FATAL_ERROR "TEST_LAUNCHER does not use run_with_test_runtime_path.cmake")
endif()
""".lstrip(),
        encoding="utf-8",
    )

    result = subprocess.run(
        ["cmake", "-S", str(source_dir), "-B", str(build_dir), "-G", "Ninja"],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr


def test_vcpkg_applocal_is_disabled_and_product_exes_copy_runtime_dlls() -> None:
    root_cmake = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    assert "VCPKG_APPLOCAL_DEPS" in root_cmake
    assert "OFF" in root_cmake

    executable_cmake_files = [
        REPO_ROOT / "runtime-app" / "CMakeLists.txt",
        REPO_ROOT / "editor-app" / "CMakeLists.txt",
        REPO_ROOT / "tools" / "asset_importer" / "CMakeLists.txt",
        REPO_ROOT / "labs" / "ui" / "dgui_lab" / "CMakeLists.txt",
        REPO_ROOT / "labs" / "ui" / "authoring_tool_reference_shell" / "CMakeLists.txt",
        REPO_ROOT / "labs" / "rendering_lab" / "CMakeLists.txt",
    ]
    for cmake_file in executable_cmake_files:
        text = cmake_file.read_text(encoding="utf-8")
        assert "duct_copy_runtime_dlls(" in text, f"{cmake_file} must own runtime DLL staging"


def test_vcpkg_runtime_scan_excludes_existing_destination_dlls() -> None:
    script = (REPO_ROOT / "cmake" / "copy_vcpkg_runtime_dlls.cmake").read_text(
        encoding="utf-8"
    )

    get_runtime_dependencies = script.index("file(GET_RUNTIME_DEPENDENCIES")
    destination_dll_scan = script.index('"${DUCT_DEST_DIR}/*.dll"')

    assert destination_dll_scan < get_runtime_dependencies
    assert "POST_EXCLUDE_FILES ${_duct_dest_runtime_dlls}" in script
    assert "CONFLICTING_DEPENDENCIES_PREFIX _duct_conflicting_deps" in script
