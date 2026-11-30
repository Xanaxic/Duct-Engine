from __future__ import annotations

import importlib.util
import json
import os
import subprocess
from pathlib import Path, PurePosixPath

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "ci" / "run_gpu_rendering_gate.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("run_gpu_rendering_gate", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def _write_gtest_xml(
    path: Path,
    *,
    suite: str = "Gpu",
    case: str = "Renders",
    failures: int = 0,
    skipped: int = 0,
) -> None:
    skipped_element = '<skipped message="No adapter" />' if skipped else ""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        f"""
<testsuites tests="1" failures="{failures}" errors="0" disabled="0" skipped="{skipped}">
  <testsuite name="{suite}" tests="1" failures="{failures}" errors="0"
             disabled="0" skipped="{skipped}">
    <testcase name="{case}" classname="{suite}">{skipped_element}</testcase>
  </testsuite>
</testsuites>
""".strip(),
        encoding="utf-8",
    )


def _make_result(
    module,
    root: Path,
    *,
    target=None,
    ctest_name: str = "duct_test_gpu::Gpu.Renders",
    gtest_name: str = "Gpu.Renders",
    returncode: int = 0,
    with_xml: bool = True,
    failures: int = 0,
    skipped: int = 0,
):
    if target is None:
        target = module.TargetSpec(name="duct_test_gpu")
    case_dir = root / "case"
    runner_dir = case_dir / "runner"
    evidence_dir = case_dir / "test"
    runner_dir.mkdir(parents=True)
    evidence_dir.mkdir()
    stdout_path = runner_dir / "stdout.log"
    stdout_path.write_text("runner output", encoding="utf-8")
    metadata_path = runner_dir / "case.json"
    metadata_path.write_text("{}", encoding="utf-8")
    xml_path = runner_dir / "gtest.xml"
    if with_xml:
        _write_gtest_xml(
            xml_path,
            suite="Gpu",
            case="Renders",
            failures=failures,
            skipped=skipped,
        )
        summary = module.parse_gtest_xml(xml_path)
    else:
        summary = module.GTestSummary()
    return module.TestResult(
        name=ctest_name,
        gtest_name=gtest_name,
        target=target,
        returncode=returncode,
        stdout_path=stdout_path,
        xml_path=xml_path,
        case_directory=case_dir,
        test_evidence_directory=evidence_dir,
        metadata_path=metadata_path,
        xml_fresh=with_xml,
        summary=summary,
    )


def _evidence_contract(module):
    return module.FailureEvidenceContract(
        producer="visual-v1",
        ready_stage="evidence-ready",
        required_files=(
            PurePosixPath("actual/frame.ppm"),
            PurePosixPath("metadata/comparison.json"),
        ),
    )


def test_checked_in_manifest_requires_startup_multi_target_and_failure_evidence_contracts() -> None:
    module = _load_module()
    manifest = module.load_manifest(
        REPO_ROOT / "tools" / "ci" / "rendering_gpu_gate_manifest.json"
    )

    assert manifest.build_directory == Path("build/debug-msvc-ninja-gpu")
    target_names = {target.name for target in manifest.required_targets}
    assert {
        "duct_test_application_startup_handoff_gpu",
        "duct_test_editor_render_path_startup_failure_gpu",
        "duct_test_d3d12_hidden_multi_target_presentation",
        "duct_test_vulkan_hidden_multi_target_presentation",
        "duct_test_vulkan_resource_contract",
        "duct_test_d3d12_resource_contract",
    } <= target_names

    evidence_contracts = {
        target.name: (
            target.failure_evidence.producer,
            target.failure_evidence.ready_stage,
            tuple(str(path) for path in target.failure_evidence.required_files),
        )
        for target in manifest.required_targets
        if target.failure_evidence is not None
    }
    assert evidence_contracts == {
        "duct_test_vulkan_rendering_golden": (
            "vulkan-clear-readback-v1",
            "evidence-ready",
            (
                "actual/clear.ppm",
                "expected/clear.ppm",
                "diff/clear.ppm",
                "metadata/comparison.json",
            ),
        ),
        "duct_test_forward_real_model_golden": (
            "forward-real-model-capture-v1",
            "evidence-ready",
            (
                "actual/viewport.ppm",
                "metadata/comparison.json",
                "metadata/adapter.json",
            ),
        ),
        "duct_test_d3d12_forward_pipeline": (
            "forward-transparency-capture-v1",
            "evidence-ready",
            (
                "actual/viewport.ppm",
                "metadata/comparison.json",
                "metadata/adapter.json",
                "metadata/validation.txt",
            ),
        ),
        "duct_test_d3d12_real_model_e2e": (
            "forward-real-model-capture-v1",
            "evidence-ready",
            (
                "actual/viewport.ppm",
                "metadata/comparison.json",
                "metadata/adapter.json",
                "metadata/validation.txt",
            ),
        ),
    }


def test_checked_in_gate_plans_both_timestamp_backends() -> None:
    module = _load_module()
    manifest = module.load_manifest(REPO_ROOT / "tools/ci/rendering_gpu_gate_manifest.json")
    # Discover one case per target; inclusion must be driven by the checked-in manifest.
    discovery = [
        module.DiscoveredTest(name=f"{target.name}::Timing.Readback", gtest_name="Timing.Readback")
        for target in manifest.required_targets
    ]
    plan = module.plan_required_tests(manifest, discovery)
    assert "duct_test_vulkan_timestamps" in {target.name for target in plan}
    assert "duct_test_d3d12_timestamps" in {target.name for target in plan}

def test_manifest_requires_schema_v2_and_rejects_legacy_artifact_boolean(
    tmp_path: Path,
) -> None:
    module = _load_module()
    manifest_path = tmp_path / "manifest.json"
    manifest_path.write_text(
        json.dumps(
            {
                "schemaVersion": 1,
                "requiredTargets": ["duct_test_gpu"],
            }
        ),
        encoding="utf-8",
    )
    with pytest.raises(module.GateConfigError, match="schemaVersion must be 2"):
        module.load_manifest(manifest_path)

    manifest_path.write_text(
        json.dumps(
            {
                "schemaVersion": 2,
                "requiredTargets": [
                    {
                        "name": "duct_test_gpu",
                        "artifactsOnFailure": True,
                    }
                ],
            }
        ),
        encoding="utf-8",
    )
    with pytest.raises(module.GateConfigError, match="obsolete"):
        module.load_manifest(manifest_path)


def test_manifest_rejects_evidence_path_traversal(tmp_path: Path) -> None:
    module = _load_module()
    manifest_path = tmp_path / "manifest.json"
    manifest_path.write_text(
        json.dumps(
            {
                "schemaVersion": 2,
                "requiredTargets": [
                    {
                        "name": "duct_test_gpu",
                        "failureEvidence": {
                            "producer": "visual-v1",
                            "readyStage": "evidence-ready",
                            "requiredFiles": ["../other-case/frame.ppm"],
                        },
                    }
                ],
            }
        ),
        encoding="utf-8",
    )
    with pytest.raises(module.GateConfigError, match="without traversal"):
        module.load_manifest(manifest_path)


def test_planner_rejects_missing_or_disabled_required_target() -> None:
    module = _load_module()
    manifest = module.GateManifest(
        required_targets=[module.TargetSpec(name="duct_test_gpu")],
        build_directory=Path("build"),
        artifact_directory=Path("artifacts"),
    )
    with pytest.raises(module.GateFailure, match="No CTest entries discovered"):
        module.plan_required_tests(
            manifest,
            [module.DiscoveredTest(name="duct_test_other::Gpu.Renders")],
        )
    with pytest.raises(module.GateFailure, match="disabled"):
        module.plan_required_tests(
            manifest,
            [module.DiscoveredTest(name="duct_test_gpu::Gpu.Renders", disabled=True)],
        )


@pytest.mark.parametrize("filters", [[], ["Gpu.*"], ["Gpu.Renders", "Gpu.OtherCase"]])
def test_planner_requires_one_exact_gtest_filter(filters: list[str]) -> None:
    module = _load_module()
    discovery = module.parse_ctest_show_only(
        {
            "tests": [{
                "name": "duct_test_gpu::Gpu.Renders",
                "command": ["launcher.exe", "--", "duct_test_gpu.exe",
                            *(f"--gtest_filter={value}" for value in filters)],
            }]
        }
    )
    manifest = module.GateManifest(
        required_targets=[module.TargetSpec(name="duct_test_gpu")],
        build_directory=Path("build"),
        artifact_directory=Path("artifacts"),
    )
    with pytest.raises(module.GateFailure, match="exact --gtest_filter"):
        module.plan_required_tests(manifest, discovery)


def test_parse_gtest_xml_captures_exact_identity_and_skips(tmp_path: Path) -> None:
    module = _load_module()
    xml_path = tmp_path / "gtest.xml"
    _write_gtest_xml(xml_path, suite="Gpu", case="CreatesDevice", skipped=1)

    result = module.parse_gtest_xml(xml_path)

    assert result.tests == 1
    assert result.skipped == 1
    assert result.case_names == ("Gpu.CreatesDevice",)


def test_parse_gtest_xml_rejects_malformed_document(tmp_path: Path) -> None:
    module = _load_module()
    xml_path = tmp_path / "gtest.xml"
    xml_path.write_text("<testsuites>", encoding="utf-8")

    with pytest.raises(module.GateFailure, match="malformed GTest XML"):
        module.parse_gtest_xml(xml_path)


def test_identity_component_is_readable_and_collision_resistant() -> None:
    module = _load_module()

    slash = module._identity_component("target::Suite/Case")
    question = module._identity_component("target::Suite?Case")

    assert slash != question
    assert slash.startswith("target_Suite_Case--")
    assert question.startswith("target_Suite_Case--")


def test_failure_evidence_cannot_be_satisfied_by_stale_shared_files(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(
        name="duct_test_gpu",
        failure_evidence=_evidence_contract(module),
    )
    result = _make_result(module, tmp_path / "current", target=target, returncode=1, failures=1)
    stale_root = tmp_path / "old-invocation"
    (stale_root / "actual").mkdir(parents=True)
    (stale_root / "actual" / "frame.ppm").write_bytes(b"stale")

    with pytest.raises(module.GateFailure, match="did not produce .*producer.json"):
        module.verify_failure_evidence(result)


def test_ready_failure_evidence_requires_exact_nonempty_case_files(tmp_path: Path) -> None:
    module = _load_module()
    target = module.TargetSpec(
        name="duct_test_gpu",
        failure_evidence=_evidence_contract(module),
    )
    result = _make_result(module, tmp_path, target=target, returncode=1, failures=1)
    producer_path = result.test_evidence_directory / "producer.json"
    producer_path.write_text(
        json.dumps({"producer": "visual-v1", "stage": "evidence-ready"}),
        encoding="utf-8",
    )
    other_case = tmp_path / "other-case" / "test"
    (other_case / "actual").mkdir(parents=True)
    (other_case / "actual" / "frame.ppm").write_bytes(b"other")
    (other_case / "metadata").mkdir()
    (other_case / "metadata" / "comparison.json").write_text("{}", encoding="utf-8")

    with pytest.raises(module.GateFailure, match="incomplete failure evidence"):
        module.verify_failure_evidence(result)

    (result.test_evidence_directory / "actual").mkdir()
    (result.test_evidence_directory / "actual" / "frame.ppm").write_bytes(b"P6")
    (result.test_evidence_directory / "metadata").mkdir()
    (result.test_evidence_directory / "metadata" / "comparison.json").write_text(
        "{}",
        encoding="utf-8",
    )
    module.verify_failure_evidence(result)


def test_setup_failure_uses_runner_evidence_without_fabricating_visual_output(
    tmp_path: Path,
) -> None:
    module = _load_module()
    target = module.TargetSpec(
        name="duct_test_gpu",
        failure_evidence=_evidence_contract(module),
    )
    result = _make_result(module, tmp_path, target=target, returncode=1, failures=1)
    (result.test_evidence_directory / "producer.json").write_text(
        json.dumps({"producer": "visual-v1", "stage": "setup"}),
        encoding="utf-8",
    )

    module.verify_failure_evidence(result)


def test_enforcement_requires_fresh_exact_gtest_xml_identity(tmp_path: Path) -> None:
    module = _load_module()
    missing = _make_result(module, tmp_path / "missing", with_xml=False)
    with pytest.raises(module.GateFailure, match="did not produce GTest XML"):
        module.enforce_results([missing], strict_no_skips=True)

    stale = _make_result(module, tmp_path / "stale")
    stale.xml_fresh = False
    with pytest.raises(module.GateFailure, match="was not fresh"):
        module.enforce_results([stale], strict_no_skips=True)

    mismatch = _make_result(
        module,
        tmp_path / "mismatch",
        ctest_name="duct_test_gpu::Gpu.OtherCase",
        gtest_name="Gpu.OtherCase",
    )
    with pytest.raises(module.GateFailure, match="identity"):
        module.enforce_results([mismatch], strict_no_skips=True)


def test_zero_test_and_structured_skip_enforcement(tmp_path: Path) -> None:
    module = _load_module()
    zero = _make_result(module, tmp_path / "zero")
    zero.summary = module.GTestSummary()
    with pytest.raises(module.GateFailure, match="reported zero GTest tests"):
        module.enforce_results([zero], strict_no_skips=True)

    skipped = _make_result(module, tmp_path / "skipped", skipped=1)
    module.enforce_results([skipped], strict_no_skips=False)
    with pytest.raises(module.GateFailure, match="reported 1 skipped test"):
        module.enforce_results([skipped], strict_no_skips=True)


def test_run_test_writes_exact_case_metadata_and_environment(tmp_path: Path, monkeypatch) -> None:
    module = _load_module()
    artifact_root = tmp_path / "artifacts"
    target = module.TargetSpec(name="duct_test_gpu")
    invocation = module.create_invocation(
        artifact_directory=artifact_root,
        preset="debug-gpu",
        strict_no_skips=True,
        targets=[target],
    )
    observed_env: dict[str, str] = {}
    display_name = "duct_test_gpu::Formats/Gpu.Renders/4-byte object <09-00 00-00>"
    exact_name = "Formats/Gpu.Renders/BC1_UNorm"

    def fake_run(args, *, cwd, env=None):
        assert env is not None
        observed_env.update(env)
        xml_path = Path(env["GTEST_OUTPUT"].removeprefix("xml:"))
        _write_gtest_xml(xml_path, suite="Formats/Gpu", case="Renders/BC1_UNorm")
        os.utime(xml_path, ns=(1, 1))
        return subprocess.CompletedProcess(args=args, returncode=0, stdout="ok")

    monkeypatch.setattr(module, "_run", fake_run)
    (discovered,) = module.parse_ctest_show_only(
        {
            "tests": [{
                "name": display_name,
                "command": ["launcher.exe", "--", "duct_test_gpu.exe",
                            f"--gtest_filter={exact_name}", "--gtest_also_run_disabled_tests"],
            }]
        }
    )
    result = module.run_test(
        discovered,
        target=target,
        ctest_executable=tmp_path / "ctest",
        preset="debug-gpu",
        invocation=invocation,
        cwd=tmp_path,
    )

    assert result.xml_fresh
    assert result.summary.case_names == (exact_name,)
    module.enforce_results([result], strict_no_skips=True)
    assert Path(observed_env["DUCT_GPU_GATE_CASE_ARTIFACT_DIR"]) == (
        result.test_evidence_directory.resolve()
    )
    metadata = json.loads(result.metadata_path.read_text(encoding="utf-8"))
    assert metadata["invocationId"] == invocation.invocation_id
    assert metadata["target"] == target.name
    assert metadata["ctestCase"] == result.name
    assert metadata["expectedGTestCase"] == exact_name


def test_resolve_ctest_executable_uses_the_configured_build_tree(tmp_path: Path) -> None:
    module = _load_module()
    build_directory = Path("build/gpu")
    cache_directory = tmp_path / build_directory
    cache_directory.mkdir(parents=True)
    configured_ctest = tmp_path / "tools" / "ctest.exe"
    configured_ctest.parent.mkdir()
    configured_ctest.touch()
    (cache_directory / "CMakeCache.txt").write_text(
        f"CMAKE_CTEST_COMMAND:INTERNAL={configured_ctest.as_posix()}\n",
        encoding="utf-8",
    )

    assert module.resolve_ctest_executable(tmp_path, build_directory) == configured_ctest


def test_resolve_ctest_executable_fails_closed_for_missing_or_stale_cache(
    tmp_path: Path,
) -> None:
    module = _load_module()
    build_directory = Path("build/gpu")
    with pytest.raises(module.GateFailure, match="Failed to read configured CTest identity"):
        module.resolve_ctest_executable(tmp_path, build_directory)

    cache_directory = tmp_path / build_directory
    cache_directory.mkdir(parents=True)
    (cache_directory / "CMakeCache.txt").write_text(
        "CMAKE_CTEST_COMMAND:INTERNAL=missing/ctest\n",
        encoding="utf-8",
    )
    with pytest.raises(module.GateFailure, match="does not exist"):
        module.resolve_ctest_executable(tmp_path, build_directory)
