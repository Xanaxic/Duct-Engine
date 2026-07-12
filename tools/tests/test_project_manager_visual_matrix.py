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
    }
    interactions = {
        state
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
