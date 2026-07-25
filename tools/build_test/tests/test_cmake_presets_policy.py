from __future__ import annotations

import json
from pathlib import Path


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()


def _load_presets() -> dict[str, object]:
    return json.loads((REPO_ROOT / "CMakePresets.json").read_text(encoding="utf-8"))


def _by_name(items: list[dict[str, object]]) -> dict[str, dict[str, object]]:
    return {str(item["name"]): item for item in items}


def test_windows_msvc_ninja_preset_is_canonical_path() -> None:
    presets = _load_presets()
    configure_presets = _by_name(presets["configurePresets"])
    build_presets = _by_name(presets["buildPresets"])
    test_presets = _by_name(presets["testPresets"])

    fast_configure = configure_presets["debug-msvc-vcpkg-ninja"]
    assert fast_configure["generator"] == "Ninja"
    assert fast_configure["binaryDir"] == "${sourceDir}/build/debug-msvc-ninja"
    assert fast_configure["condition"] == {
        "type": "equals",
        "lhs": "${hostSystemName}",
        "rhs": "Windows",
    }
    assert fast_configure["cacheVariables"] == {
        "CMAKE_BUILD_TYPE": "Debug",
        "CMAKE_EXPORT_COMPILE_COMMANDS": "ON",
        "CMAKE_TOOLCHAIN_FILE": "${sourceDir}/cmake/duct_vcpkg_toolchain.cmake",
        "VCPKG_INSTALLED_DIR": "${sourceDir}/build/debug/vcpkg_installed",
        "VCPKG_TARGET_TRIPLET": "x64-windows",
        "VCPKG_MANIFEST_INSTALL": "OFF",
        "CMAKE_CXX_COMPILER": "cl",
    }

    assert build_presets["debug-msvc-vcpkg-ninja"]["configurePreset"] == (
        "debug-msvc-vcpkg-ninja"
    )
    fast_test = test_presets["debug-msvc-ninja-no-benchmark"]
    assert fast_test["configurePreset"] == "debug-msvc-vcpkg-ninja"
    assert fast_test["filter"] == {"exclude": {"label": "benchmark"}}
    assert fast_test["output"] == {"outputOnFailure": True}


def test_windows_gpu_gate_uses_dedicated_msvc_ninja_tree() -> None:
    presets = _load_presets()
    configure_presets = _by_name(presets["configurePresets"])
    build_presets = _by_name(presets["buildPresets"])
    test_presets = _by_name(presets["testPresets"])

    gpu_configure = configure_presets["debug-msvc-vcpkg-ninja-gpu"]
    assert gpu_configure["inherits"] == "debug-msvc-vcpkg-ninja"
    assert gpu_configure["binaryDir"] == "${sourceDir}/build/debug-msvc-ninja-gpu"
    assert gpu_configure["cacheVariables"] == {"DUCT_ENABLE_GPU_TESTS": "ON"}

    assets_configure = configure_presets["debug-msvc-vcpkg-ninja-gpu-assets"]
    assert assets_configure["inherits"] == "debug-msvc-vcpkg-ninja-gpu"
    assert assets_configure["cacheVariables"] == {"DUCT_FETCH_TEST_ASSETS": "ON"}

    assert build_presets["debug-msvc-vcpkg-ninja-gpu"]["configurePreset"] == (
        "debug-msvc-vcpkg-ninja-gpu"
    )
    assert test_presets["debug-gpu"]["configurePreset"] == "debug-msvc-vcpkg-ninja-gpu"
    assert test_presets["debug-gpu"]["filter"] == {"include": {"label": "gpu"}}


def test_windows_nmake_presets_are_deprecated_fallbacks() -> None:
    presets = _load_presets()
    configure_presets = _by_name(presets["configurePresets"])

    nmake_configure = configure_presets["debug-vcpkg-nmake"]
    assert nmake_configure["generator"] == "NMake Makefiles"
    assert nmake_configure["binaryDir"] == "${sourceDir}/build/debug-nmake"
    assert "deprecated" in nmake_configure["displayName"].lower()

    legacy_configure = configure_presets["debug-vcpkg"]
    assert legacy_configure["generator"] == "NMake Makefiles"
    assert "legacy NMake alias" in legacy_configure["displayName"]

    legacy_gpu_configure = configure_presets["debug-vcpkg-gpu"]
    assert legacy_gpu_configure["inherits"] == "debug-vcpkg"
    assert "deprecated" in legacy_gpu_configure["displayName"].lower()


def test_strict_gpu_workflow_uses_only_the_canonical_ninja_gpu_tree() -> None:
    workflow = (REPO_ROOT / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")

    assert "cmake --preset debug-msvc-vcpkg-ninja-gpu-assets" in workflow
    assert "cmake --build --preset debug-msvc-vcpkg-ninja-gpu" in workflow
    assert "build/debug-msvc-ninja-gpu/gpu-rendering-artifacts" in workflow
    assert "cmake --preset debug-vcpkg-gpu-assets" not in workflow
    assert "cmake --build --preset debug-vcpkg-gpu" not in workflow
