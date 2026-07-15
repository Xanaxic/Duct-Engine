from __future__ import annotations

import json
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]


def test_project_manager_visual_matrix_covers_required_oracle_states() -> None:
    manifest = json.loads(
        (REPO_ROOT / "tools/ui_visual/project_manager_visual_matrix.json").read_text(
            encoding="utf-8"
        )
    )

    assert manifest["dpiPercents"] == [100, 150]
    assert manifest["windowStates"] == ["restored", "maximized"]
    assert set(manifest["scenarios"]) == {
        "projects",
        "templates-all",
        "templates-built-in",
        "templates-custom",
        "settings",
        "new-project",
        "save-template",
        "remove-project-confirmation",
        "delete-template-confirmation",
        "projects-empty",
        "recent-index-error",
    }
    assert manifest["version"] == 2
    interactions = {
        state["id"]
        for case in manifest["interactionCases"]
        for state in case["states"]
    }
    assert {
        "chrome-minimize-hover",
        "chrome-maximize-hover",
        "chrome-close-hover",
        "chrome-maximize-pressed",
        "language-dropdown-open",
        "modal-scrollbar-hover",
    } <= interactions
    for case in manifest["interactionCases"]:
        for state in case["states"]:
            assert set(state) == {"id", "action", "anchor", "logicalOffset"}
            assert state["action"] in {"hover", "press", "click"}
            assert state["anchor"] in {"top-left", "top-right", "center"}
            assert set(state["logicalOffset"]) == {"x", "y"}

    cases_per_dpi = len(manifest["windowStates"]) * (
        len(manifest["scenarios"])
        + sum(len(case["states"]) for case in manifest["interactionCases"])
    )
    assert len(manifest["dpiPercents"]) * cases_per_dpi == 68


def test_visual_tools_have_no_baseline_update_or_tolerance_escape_hatch() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    verify = (
        REPO_ROOT
        / "tools/ui_visual/verify_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    runner = (
        REPO_ROOT / "tools/ui_visual/run_project_manager_visual_matrix.ps1"
    ).read_text(encoding="utf-8")

    combined = (capture + verify + runner).lower()
    assert "accept" not in combined
    assert "updatebaseline" not in combined
    assert "tolerance" not in combined
    assert "differing-bytes" in combined


def test_visual_matrix_runner_can_capture_evidence_without_promoting_baselines() -> None:
    runner = (
        REPO_ROOT / "tools/ui_visual/run_project_manager_visual_matrix.ps1"
    ).read_text(encoding="utf-8")

    assert "[switch]$CaptureOnly" in runner
    assert "CaptureOnly requires Capture" in runner
    assert "if ($CaptureOnly)" in runner
    assert "continue" in runner
    assert "$LASTEXITCODE" not in runner


def test_capture_waits_for_presented_frames_and_three_exact_client_frames() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")

    assert "--pm-visual-preview-capture-sync" in capture
    assert "Wait-PresentedFrame" in capture
    assert "DUCT_PM_VISUAL_FRAME_READY" in capture
    assert "StableFrameCount = 3" in capture
    assert "CaptureScreenRectAndHash" in capture
    assert "IsZoomed" in capture
    assert "Start-Sleep -Milliseconds 600" not in capture
    assert "Start-Sleep -Milliseconds 750" not in capture


def test_capture_coordinates_are_manifest_driven() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    runner = (
        REPO_ROOT / "tools/ui_visual/run_project_manager_visual_matrix.ps1"
    ).read_text(encoding="utf-8")

    assert "switch ($Interaction)" not in capture
    assert "-Action $case.Action" in runner
    assert "-Anchor $case.Anchor" in runner
    assert "-LogicalOffsetX $case.LogicalOffsetX" in runner
    assert "-LogicalOffsetY $case.LogicalOffsetY" in runner


def test_preview_capture_marker_is_app_private_and_present_gated() -> None:
    main = (REPO_ROOT / "editor-app/main.cpp").read_text(encoding="utf-8")
    render_path = (
        REPO_ROOT / "editor-app/app/manager/project_manager_render_path.cpp"
    ).read_text(encoding="utf-8")

    assert "--pm-visual-preview-capture-sync" in main
    assert "DUCT_PM_VISUAL_FRAME_READY version=1 frame=" in render_path
    present = render_path[render_path.index("ProjectManagerRenderPath::PresentRenderFrame") :]
    assert present.index("present.IsOk()") < present.index("DUCT_PM_VISUAL_FRAME_READY")
