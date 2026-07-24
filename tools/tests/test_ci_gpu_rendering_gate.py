from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "ci" / "run_gpu_rendering_gate.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("run_gpu_rendering_gate", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def test_checked_in_manifest_requires_pr1_startup_and_multi_target_contracts() -> None:
    module = _load_module()
    manifest = module.load_manifest(
        REPO_ROOT / "tools" / "ci" / "rendering_gpu_gate_manifest.json"
    )

    target_names = {target.name for target in manifest.required_targets}
    assert {
        "duct_test_application_startup_handoff_gpu",
        "duct_test_d3d12_hidden_multi_target_presentation",
        "duct_test_vulkan_hidden_multi_target_presentation",
    } <= target_names


def test_manifest_validation_rejects_missing_required_targets(tmp_path: Path) -> None:
    module = _load_module()
    manifest_path = tmp_path / "manifest.json"
    manifest_path.write_text(json.dumps({"schemaVersion": 1}), encoding="utf-8")

    with pytest.raises(module.GateConfigError, match="requiredTargets"):
        module.load_manifest(manifest_path)


def test_planner_rejects_required_target_with_zero_discovered_tests() -> None:
    module = _load_module()
    manifest = module.GateManifest(
        required_targets=[
            module.TargetSpec(name="duct_test_vulkan_clear"),
        ],
        artifact_directory=Path("build/debug-vcpkg-gpu/gpu-rendering-artifacts"),
    )
    discovered = [
        module.DiscoveredTest(name="duct_test_textured_quad::Renders", disabled=False),
    ]

    with pytest.raises(module.GateFailure, match="No CTest entries discovered"):
        module.plan_required_tests(manifest, discovered)


def test_planner_rejects_disabled_required_ctest_entry() -> None:
    module = _load_module()
    manifest = module.GateManifest(
        required_targets=[
            module.TargetSpec(name="duct_test_vulkan_clear"),
        ],
        artifact_directory=Path("build/debug-vcpkg-gpu/gpu-rendering-artifacts"),
    )
    discovered = [
        module.DiscoveredTest(name="duct_test_vulkan_clear::Renders", disabled=True),
    ]

    with pytest.raises(module.GateFailure, match="disabled"):
        module.plan_required_tests(manifest, discovered)


def test_parse_gtest_xml_counts_skipped_tests(tmp_path: Path) -> None:
    module = _load_module()
    xml_path = tmp_path / "gtest.xml"
    xml_path.write_text(
        """
<testsuites tests="1" failures="0" disabled="0" errors="0">
  <testsuite name="Gpu" tests="1" failures="0" skipped="1">
    <testcase name="CreatesDevice">
      <skipped message="No present-capable adapter" />
    </testcase>
  </testsuite>
</testsuites>
""".strip(),
        encoding="utf-8",
    )

    result = module.parse_gtest_xml(xml_path)

    assert result.tests == 1
    assert result.skipped == 1


def test_failed_artifact_required_target_requires_output_files(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(
        name="duct_test_forward_real_model_golden",
        artifacts_on_failure=True,
    )
    artifact_dir = tmp_path / "artifacts"

    with pytest.raises(module.GateFailure, match="did not produce required failure artifacts"):
        module.verify_failure_artifacts(target, artifact_dir)

    (artifact_dir / "actual" / "frame.png").parent.mkdir(parents=True)
    (artifact_dir / "actual" / "frame.png").write_bytes(b"fake")

    module.verify_failure_artifacts(target, artifact_dir)


def test_successful_ctest_result_requires_gtest_xml(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(name="duct_test_vulkan_clear")
    result = module.TestResult(
        name="duct_test_vulkan_clear::Renders",
        target=target,
        returncode=0,
        stdout_path=tmp_path / "stdout.log",
        xml_path=tmp_path / "missing.xml",
    )

    with pytest.raises(module.GateFailure, match="did not produce GTest XML"):
        module.enforce_results([result], strict_no_skips=True, artifact_dir=tmp_path)


def test_gtest_xml_with_zero_tests_is_failure(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(name="duct_test_vulkan_clear")
    xml_path = tmp_path / "gtest.xml"
    xml_path.write_text('<testsuites tests="0" failures="0" skipped="0" />', encoding="utf-8")
    result = module.TestResult(
        name="duct_test_vulkan_clear::Renders",
        target=target,
        returncode=0,
        stdout_path=tmp_path / "stdout.log",
        xml_path=xml_path,
        summary=module.parse_gtest_xml(xml_path),
    )

    with pytest.raises(module.GateFailure, match="reported zero GTest tests"):
        module.enforce_results([result], strict_no_skips=True, artifact_dir=tmp_path)


def test_structured_gtest_skip_is_rejected_only_in_strict_mode(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(name="duct_test_triangle_frame_graph")
    xml_path = tmp_path / "gtest.xml"
    xml_path.write_text(
        """
<testsuites tests="1" failures="0" disabled="0" errors="0">
  <testsuite name="TriangleFrameGraphIntegration"
             tests="1" failures="0" disabled="0" skipped="1">
    <testcase name="RendersTriangleFrames">
      <skipped message="No Vulkan-capable GPU found" />
    </testcase>
  </testsuite>
</testsuites>
""".strip(),
        encoding="utf-8",
    )
    result = module.TestResult(
        name="duct_test_triangle_frame_graph::TriangleFrameGraphIntegration.RendersTriangleFrames",
        target=target,
        returncode=0,
        stdout_path=tmp_path / "stdout.log",
        xml_path=xml_path,
        summary=module.parse_gtest_xml(xml_path),
    )

    module.enforce_results([result], strict_no_skips=False, artifact_dir=tmp_path)
    with pytest.raises(module.GateFailure, match="reported 1 skipped test"):
        module.enforce_results([result], strict_no_skips=True, artifact_dir=tmp_path)
