from __future__ import annotations

import json
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MATRIX_PATH = REPO_ROOT / "tools/ui_visual/editor_ui_preview_visual_matrix.json"

REQUIRED_CONTRACT_SCENARIOS = {
    "workspace-scene-default",
    "workspace-materials-default",
    "workspace-animation-default",
    "workspace-profiler-default",
    "pane-asset-browser-list",
    "pane-hierarchy-detached",
    "pane-inspector-fills-right",
    "pane-right-stack-empty",
    "pane-toolbox-collapsed",
    "pane-toolbox-detached",
    "pane-bottom-one-removed",
    "pane-bottom-empty",
    "pane-viewport-detached",
    "workspace-middle-tab-detached",
    "workspace-tab-redocked",
    "workspace-host-closed",
    "tool-host-closed",
    "secondary-window-active",
    "secondary-window-inactive",
    "secondary-window-dpi150",
}
HOST_KINDS = {"primary-editor", "workspace", "tool"}


def _matrix() -> dict[str, object]:
    return json.loads(MATRIX_PATH.read_text(encoding="utf-8"))


def test_contract_scenario_catalog_is_complete_and_unique() -> None:
    matrix = _matrix()
    scenarios = matrix["contract_scenarios"]
    ids = [scenario["id"] for scenario in scenarios]

    assert len(ids) == len(set(ids))
    assert set(ids) == REQUIRED_CONTRACT_SCENARIOS
    for scenario in scenarios:
        assert scenario["status"] in {"implemented", "planned"}
        assert scenario["required_host_kind"] in HOST_KINDS


def test_detach_scenarios_declare_transaction_boundaries_and_collapse() -> None:
    scenarios = _matrix()["contract_scenarios"]
    detach_scenarios = [
        scenario for scenario in scenarios if scenario["operation"] == "detach"
    ]

    assert {scenario["id"] for scenario in detach_scenarios} == {
        "pane-hierarchy-detached",
        "pane-toolbox-detached",
        "pane-viewport-detached",
        "workspace-middle-tab-detached",
    }
    for scenario in detach_scenarios:
        assert set(scenario["source"]) == {"host_kind", "container"}
        assert set(scenario["target"]) == {"host_kind", "container"}
        assert scenario["source"]["host_kind"] in HOST_KINDS
        assert scenario["target"]["host_kind"] in HOST_KINDS
        assert scenario["source"]["container"]
        assert scenario["target"]["container"]
        assert scenario["expected_collapse_behavior"]


def test_planned_scenarios_cannot_reference_approved_png_baselines() -> None:
    matrix = _matrix()
    baseline_ids = {baseline["id"] for baseline in matrix["baselines"]}

    for scenario in matrix["contract_scenarios"]:
        if scenario["status"] == "planned":
            assert "baseline_id" not in scenario
            assert "baseline" not in scenario
            assert "pixel_sha256" not in scenario
            assert "png_sha256" not in scenario
        else:
            assert scenario["baseline_id"] in baseline_ids


def test_approved_baseline_corpus_remains_exactly_version_two() -> None:
    matrix = _matrix()

    assert matrix["version"] == 2
    assert matrix["capture_contract"] == "app-owned-gpu-readback"
    assert len(matrix["baselines"]) == 26
    for baseline in matrix["baselines"]:
        assert baseline["pixel_sha256"]
        assert baseline["png_sha256"]
        assert baseline["baseline"].endswith(".png")
