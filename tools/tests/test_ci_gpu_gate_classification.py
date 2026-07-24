from __future__ import annotations

import importlib.util
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "ci" / "classify_changed_paths.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("classify_changed_paths", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def test_rendering_paths_require_gpu_gate() -> None:
    module = _load_module()

    result = module.classify_paths([
        "engine/rendering/vulkan/vk_device.cpp",
        "shaders/forward/scene.vert",
    ])

    assert result.requires_gpu is True
    assert "engine/rendering/vulkan/vk_device.cpp" in result.matched_paths
    assert "shaders/forward/scene.vert" in result.matched_paths


def test_rf19_and_workflow_paths_require_gpu_gate() -> None:
    module = _load_module()

    result = module.classify_paths([
        ".github/workflows/ci.yml",
        "docs/plans/batch-rf-19-ci-golden-performance-gates-spec.md",
    ])

    assert result.requires_gpu is True
    assert ".github/workflows/ci.yml" in result.matched_paths
    assert "docs/plans/batch-rf-19-ci-golden-performance-gates-spec.md" in result.matched_paths


def test_gpu_application_and_shared_helper_paths_require_gpu_gate() -> None:
    module = _load_module()

    result = module.classify_paths([
        "tests/integration/application/test_application_startup_handoff_gpu.cpp",
        "tests/shared/rendering/gpu_test_helpers.h",
    ])

    assert result.requires_gpu is True
    assert result.matched_paths == [
        "tests/integration/application/test_application_startup_handoff_gpu.cpp",
        "tests/shared/rendering/gpu_test_helpers.h",
    ]


def test_unrelated_docs_do_not_require_gpu_gate() -> None:
    module = _load_module()

    result = module.classify_paths([
        "docs/engineering/local-windows-setup.md",
        "docs/README.md",
    ])

    assert result.requires_gpu is False
    assert result.matched_paths == []


def test_backslash_paths_are_normalized_before_matching() -> None:
    module = _load_module()

    result = module.classify_paths([
        r"tests\integration\rendering\test_vulkan_clear.cpp",
    ])

    assert result.requires_gpu is True
    assert "tests/integration/rendering/test_vulkan_clear.cpp" in result.matched_paths
