"""Cold triplet configuration with repository-local and external vcpkg layouts."""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]


@pytest.mark.parametrize("triplet", ["x64-linux", "x64-windows"])
@pytest.mark.parametrize("port", ["directxtex", "fmt"])
@pytest.mark.parametrize("external", [False, True], ids=["local", "external"])
def test_overlay_triplet_preserves_builtin_contract_in_both_layouts(
    tmp_path: Path, triplet: str, port: str, external: bool
) -> None:
    cmake = shutil.which("cmake")
    ninja = shutil.which("ninja")
    if not cmake or not ninja:
        pytest.skip("Cold triplet configuration requires CMake and Ninja")
    upstream = Path(os.environ.get("VCPKG_ROOT", REPO_ROOT / "extern" / "vcpkg"))
    builtin = upstream / "triplets" / f"{triplet}.cmake"
    assert builtin.is_file(), f"Pinned vcpkg triplet not found: {builtin}"

    workspace = tmp_path / "workspace"
    overlay = workspace / "cmake" / "vcpkg-triplets"
    overlay.mkdir(parents=True)
    shutil.copyfile(
        REPO_ROOT / "cmake" / "vcpkg-triplets" / builtin.name, overlay / builtin.name
    )
    vcpkg = tmp_path / "external-vcpkg" if external else workspace / "extern" / "vcpkg"
    (vcpkg / "triplets").mkdir(parents=True)
    shutil.copyfile(builtin, vcpkg / "triplets" / builtin.name)
    if external:
        assert not (workspace / "extern").exists()

    (workspace / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(TripletContract NONE)\n"
        'include("$ENV{VCPKG_ROOT}/triplets/${TRIPLET}.cmake")\n'
        "foreach(key TARGET_ARCHITECTURE CRT_LINKAGE LIBRARY_LINKAGE CMAKE_SYSTEM_NAME)\n"
        '  set(builtin_${key} "${VCPKG_${key}}")\n'
        "  unset(VCPKG_${key})\n"
        "endforeach()\n"
        'include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/vcpkg-triplets/${TRIPLET}.cmake")\n'
        "foreach(key TARGET_ARCHITECTURE CRT_LINKAGE LIBRARY_LINKAGE CMAKE_SYSTEM_NAME)\n"
        '  if(NOT "${VCPKG_${key}}" STREQUAL "${builtin_${key}}")\n'
        '    message(FATAL_ERROR "Changed pinned default: ${key}")\n'
        "  endif()\n"
        "endforeach()\n"
        'file(WRITE "${CMAKE_BINARY_DIR}/debug-options.txt" '
        '"${VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG}")\n',
        encoding="utf-8",
    )
    build = tmp_path / "configure"
    result = subprocess.run(
        [
            cmake, "-S", str(workspace), "-B", str(build), "-G", "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={ninja}", f"-DTRIPLET={triplet}", f"-DPORT={port}",
        ],
        env={**os.environ, "VCPKG_ROOT": str(vcpkg)},
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        check=False,
    )
    assert result.returncode == 0, result.stdout
    options = (build / "debug-options.txt").read_text(encoding="utf-8")
    if port != "directxtex":
        assert options == ""
    elif triplet == "x64-windows":
        assert options.split(";") == [
            "-DCMAKE_C_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2",
            "-DCMAKE_CXX_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2",
        ]
    else:
        assert options.split(";") == [
            "-DCMAKE_C_FLAGS_DEBUG:STRING=-g -O2",
            "-DCMAKE_CXX_FLAGS_DEBUG:STRING=-g -O2",
        ]
