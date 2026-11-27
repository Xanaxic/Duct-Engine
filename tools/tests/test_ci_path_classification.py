"""Tests for hosted CI, deep-audit, and GPU path classification."""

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


def test_live_logging_requires_concurrency_audit() -> None:
    module = _load_module()
    result = module.classify_paths(["engine/core/log/log.cpp"])
    assert result.requires_concurrency_audit is True


def test_rendering_paths_require_gpu_gate() -> None:
    module = _load_module()

    result = module.classify_paths([
        "engine/rendering/vulkan/device/vk_device.cpp",
        "shaders/forward/scene.vert",
    ])

    assert result.requires_gpu is True
    assert result.requires_cpp is True
    assert result.requires_sanitizers is True
    assert result.requires_concurrency_audit is True
    assert "engine/rendering/vulkan/device/vk_device.cpp" in result.matched_paths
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
    assert result.requires_cpp is False
    assert result.requires_sanitizers is False
    assert result.matched_paths == []


def test_backslash_paths_are_normalized_before_matching() -> None:
    module = _load_module()

    result = module.classify_paths([
        r"tests\integration\rendering\backends\test_vulkan_clear.cpp",
    ])

    assert result.requires_gpu is True
    assert "tests/integration/rendering/backends/test_vulkan_clear.cpp" in result.matched_paths


def test_unknown_and_empty_changes_fail_closed_for_cpp() -> None:
    module = _load_module()

    unknown = module.classify_paths(["new-subsystem/contract.data"])
    empty = module.classify_paths([])

    assert unknown.requires_cpp is True
    assert unknown.cpp_paths == ["new-subsystem/contract.data"]
    assert empty.requires_cpp is True
    assert empty.cpp_paths == []


def test_concurrency_and_benchmark_advisories_are_independent() -> None:
    module = _load_module()

    concurrency = module.classify_paths(["engine/jobs/job_system.cpp"])
    benchmark = module.classify_paths(["tests/benchmark/math/bench_vec3.cpp"])

    assert concurrency.requires_concurrency_audit is True
    assert concurrency.requires_benchmark is False
    assert benchmark.requires_concurrency_audit is False
    assert benchmark.requires_benchmark is True


def test_full_audit_marks_the_complete_tracked_tree() -> None:
    module = _load_module()

    result = module.classify_full_audit([
        "engine/rendering/vulkan/device/vk_device.cpp",
        "docs/README.md",
    ])

    assert result.mode == "full"
    assert result.requires_cpp is True
    assert result.requires_sanitizers is True
    assert result.requires_gpu is True
    assert result.as_dict()["mode"] == "full"


def test_explicit_path_classification_is_not_marked_full() -> None:
    module = _load_module()

    result = module.classify_paths(["docs/README.md"])

    assert result.mode == "paths"


def test_full_audit_paths_lists_tracked_sources() -> None:
    module = _load_module()

    paths = module.full_audit_paths(REPO_ROOT)

    assert "tools/ci/classify_changed_paths.py" in paths
    assert all("\\" not in path for path in paths)
