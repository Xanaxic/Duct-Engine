from __future__ import annotations

import json
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]


def _powershell() -> str | None:
    return shutil.which("pwsh") or shutil.which("powershell")


def _write_solid_rgba_png(
    path: Path,
    width: int,
    height: int,
    color: tuple[int, int, int, int],
    overrides: dict[tuple[int, int], tuple[int, int, int, int]],
) -> None:
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            row.extend(overrides.get((x, y), color))
        rows.append(bytes(row))

    def chunk(kind: bytes, payload: bytes) -> bytes:
        body = kind + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body))

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(b"".join(rows)))
        + chunk(b"IEND", b"")
    )


def _run_exact_verifier(
    capture: Path, baseline: Path
) -> subprocess.CompletedProcess[str]:
    if sys.platform != "win32":
        pytest.skip("The exact RGBA verifier requires Windows GDI+")
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise the Windows RGBA verifier")
    return subprocess.run(
        [
            shell,
            "-NoProfile",
            "-File",
            str(REPO_ROOT / "tools/ui_visual/verify_project_manager_visual_preview.ps1"),
            "-CapturePath",
            str(capture),
            "-BaselinePath",
            str(baseline),
        ],
        capture_output=True,
        text=True,
        check=False,
    )


def test_exact_verifier_accepts_identical_client_surfaces(tmp_path: Path) -> None:
    baseline = tmp_path / "baseline.png"
    capture = tmp_path / "capture.png"
    _write_solid_rgba_png(baseline, 32, 24, (10, 20, 30, 255), {})
    _write_solid_rgba_png(capture, 32, 24, (10, 20, 30, 255), {})

    result = _run_exact_verifier(capture, baseline)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "Exact app-owned client RGBA match" in result.stdout


def test_exact_verifier_rejects_any_client_pixel_difference(tmp_path: Path) -> None:
    baseline = tmp_path / "baseline.png"
    capture = tmp_path / "capture.png"
    _write_solid_rgba_png(baseline, 32, 24, (10, 20, 30, 255), {})
    _write_solid_rgba_png(
        capture,
        32,
        24,
        (10, 20, 30, 255),
        {(0, 0): (90, 80, 70, 255)},
    )

    result = _run_exact_verifier(capture, baseline)

    assert result.returncode != 0
    assert "first-pixel=(0,0)" in result.stdout + result.stderr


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
    assert manifest["version"] == 4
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
        "project-list-scrollbar-hover",
    } <= interactions
    for case in manifest["interactionCases"]:
        for state in case["states"]:
            assert set(state) in (
                {"id", "action", "target"},
                {"id", "action", "target", "windowStates"},
                {"id", "action", "target", "windowStates", "dpiPercents"},
            )
            assert state["action"] in {"hover", "press", "click"}
            assert state["target"] in {
                "chrome.minimize",
                "chrome.maximize",
                "chrome.close",
                "settings.language",
                "projects.scrollbar.thumb",
            }
            if "windowStates" in state:
                assert set(state["windowStates"]) <= set(manifest["windowStates"])
            if "dpiPercents" in state:
                assert set(state["dpiPercents"]) <= set(manifest["dpiPercents"])

    scrollbar = next(
        state
        for case in manifest["interactionCases"]
        for state in case["states"]
        if state["id"] == "project-list-scrollbar-hover"
    )
    assert scrollbar["windowStates"] == ["restored"]
    assert scrollbar["dpiPercents"] == [100]

    base_cases_per_dpi = len(manifest["windowStates"]) * len(manifest["scenarios"])
    interaction_cases = sum(
        len(state.get("windowStates", manifest["windowStates"]))
        * len(state.get("dpiPercents", manifest["dpiPercents"]))
        for case in manifest["interactionCases"]
        for state in case["states"]
    )
    base_cases = len(manifest["dpiPercents"]) * base_cases_per_dpi
    assert base_cases + interaction_cases == 65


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
    assert "$interaction.windowStates -notcontains $windowState" in runner
    assert "$interaction.dpiPercents -notcontains $DpiPercent" in runner


def test_visual_matrix_compare_requires_approved_complete_baseline_corpus() -> None:
    manifest = json.loads(
        (REPO_ROOT / "tools/ui_visual/project_manager_visual_matrix.json").read_text(
            encoding="utf-8"
        )
    )
    runner = (
        REPO_ROOT / "tools/ui_visual/run_project_manager_visual_matrix.ps1"
    ).read_text(encoding="utf-8")

    assert manifest["baselineManifest"].endswith("baseline_manifest.json")
    assert "project_manager_visual_baselines.py" in runner
    baseline_gate = runner[
        runner.index("if (-not $CaptureOnly)") : runner.index("foreach ($case in $cases)")
    ]
    assert " check " in baseline_gate
    assert "--repo-root" in baseline_gate
    assert "--matrix" in baseline_gate
    assert "--manifest" in baseline_gate
    assert "$LASTEXITCODE -ne 0" in baseline_gate


def test_capture_accepts_every_manifest_scenario() -> None:
    manifest = json.loads(
        (REPO_ROOT / "tools/ui_visual/project_manager_visual_matrix.json").read_text(
            encoding="utf-8"
        )
    )
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    validate_set_start = capture.index("[ValidateSet(")
    validate_set_end = capture.index(")]", validate_set_start)
    scenario_validate_set = capture[validate_set_start:validate_set_end]

    for scenario in manifest["scenarios"]:
        assert f'"{scenario}"' in scenario_validate_set


def test_capture_waits_for_presented_frames_and_three_exact_client_frames() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")

    assert "--pm-visual-preview-capture-sync" in capture
    assert "Wait-PresentedFrame" in capture
    assert "DUCT_PM_VISUAL_FRAME_READY" in capture
    assert "StableFrameCount = 3" in capture
    assert "CaptureWindowClientAndHash" in capture
    assert "IsZoomed" in capture
    assert "MonitorFromWindow" in capture
    assert "GetMonitorInfo" in capture
    assert "Assert-MaximizedClientWithinWorkArea" in capture
    assert "Start-Sleep -Milliseconds 600" not in capture
    assert "Start-Sleep -Milliseconds 750" not in capture


def test_capture_uses_one_physical_coordinate_space_at_high_dpi() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")

    awareness = capture.index("SetProcessDpiAwarenessContext")
    drawing = capture.index("Add-Type -AssemblyName System.Drawing")
    capture_pixels = capture.index("CaptureWindowClientAndHash")
    assert awareness < drawing < capture_pixels
    assert "GetAwarenessFromDpiAwarenessContext" in capture
    assert "[IntPtr]::new(-4)" in capture
    assert "DwmFlush" in capture


def test_exact_oracle_captures_the_window_owned_client_surface() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")

    assert "PrintWindow" in capture
    assert capture.count("CaptureWindowClientAndHash(") == 3
    assert "CaptureScreenRectAndHash" not in capture
    assert "Project Manager client capture is entirely black" in capture


def test_capture_applies_target_window_geometry_before_first_present() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    main = capture[capture.index("$process = Start-Process") :]

    assert main.index("GetDpiForWindow") < main.index("Wait-PresentedFrame")
    assert main.index("Set-RestoredLogicalClientSize") < main.index(
        "Wait-PresentedFrame"
    )
    assert "while ($settledMatches -lt $StableFrameCount)" in main
    assert main.index("CaptureWindowClientAndHash") < main.index('if ($Action -ne "none")')


def test_capture_neutralizes_pointer_before_stability_sampling() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    main = capture[capture.index("$process = Start-Process") :]

    neutralize = main.index("Set-NeutralCapturePointer")
    settle = main.index("while ($settledMatches -lt $StableFrameCount)")
    interaction = main.index('if ($Action -ne "none")')
    assert neutralize < settle < interaction
    neutral_function = capture[
        capture.index("function Set-NeutralCapturePointer") : capture.index(
            "function New-StabilityDeadline"
        )
    ]
    assert "Send-ClientMouseMove $Window -1 -1" in neutral_function
    assert "0x02A3" in neutral_function


def test_capture_keeps_the_product_window_above_screen_occluders() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    main = capture[capture.index("$process = Start-Process") :]

    topmost = main.index("Set-CaptureWindowTopmost")
    first_sample = main.index("CaptureWindowClientAndHash")
    assert "SetWindowPos" in capture
    assert topmost < first_sample


def test_capture_stability_loops_have_total_deadlines() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    main = capture[capture.index("$process = Start-Process") :]

    assert main.count("New-StabilityDeadline") == 2
    assert main.count("Assert-StabilityDeadline") == 2


def test_capture_enters_maximized_state_through_the_product_system_command() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    maximize = capture[
        capture.index('if ($WindowState -eq "maximized")') :
        capture.index("$presentedFrame = Wait-PresentedFrame")
    ]

    assert "SendMessage" in maximize
    assert maximize.count("0xF030") == 2
    assert "0xF120" in maximize
    assert "repeated-maximize validation" in maximize
    assert "ShowWindow($window, 3)" not in maximize


def test_custom_chrome_region_update_is_not_reentrant_from_windowposchanged() -> None:
    chrome = (
        REPO_ROOT / "engine/platform/win32/window_chrome_sdl3_win32.cpp"
    ).read_text(encoding="utf-8")
    window_position_changed = chrome[
        chrome.index("case WM_WINDOWPOSCHANGED:") : chrome.index(
            "case WM_TIMER:", chrome.index("case WM_WINDOWPOSCHANGED:")
        )
    ]
    window_size = chrome[
        chrome.index("case WM_SIZE:") : chrome.index(
            "case WM_WINDOWPOSCHANGED:", chrome.index("case WM_SIZE:")
        )
    ]

    assert "ApplyRoundedWindowRegion" not in window_position_changed
    assert "SetWindowRgn" not in window_position_changed
    assert "ApplyRoundedWindowRegion" in window_size


def test_capture_waits_for_the_product_window_without_console_fallback() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    startup = capture[
        capture.index("$deadline = [DateTime]::UtcNow.AddSeconds($StartupTimeoutSeconds)") :
        capture.index("$dpi = [DuctVisualCaptureNative]::GetDpiForWindow($window)")
    ]

    assert 'FindTopLevelWindow($process.Id, "Duct Engine")' in startup
    assert "$process.MainWindowHandle" not in startup
    assert 'throw "Timed out waiting for the Project Manager window."' in startup


def test_capture_converges_on_exact_restored_client_size() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    resize = capture[
        capture.index("function Set-RestoredLogicalClientSize") :
        capture.index("function Get-LatestPresentedFrame")
    ]

    assert "for ($attempt = 0; $attempt -lt 4; $attempt++)" in resize
    assert resize.index("Get-ClientGeometry") < resize.index("MoveWindow")
    assert "$client.Width -eq $targetClientWidth" in resize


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
    assert "-Target $case.Target" in runner
    assert "-Anchor" not in runner
    assert "-ClientOffsetX" not in runner
    assert "-ClientOffsetY" not in runner
    assert "Resolve-ClientPoint" not in capture
    assert "DUCT_PM_VISUAL_TARGET" in capture
    assert "$clientCenterX = ($targetRecord.MinX + $targetRecord.MaxX) / 2.0" in capture
    assert "$clientCenterY = ($targetRecord.MinY + $targetRecord.MaxY) / 2.0" in capture
    target_resolution = capture[
        capture.index("$targetRecord = Wait-VisualTarget") :
        capture.index("Assert-NativeHitTest", capture.index("$targetRecord = Wait-VisualTarget"))
    ]
    assert "X = [Math]::Round($clientCenterX)" in target_resolution
    assert "Y = [Math]::Round($clientCenterY)" in target_resolution
    assert "* $scale" not in target_resolution
    assert "Assert-NativeHitTest" in capture
    assert "SendMessage" in capture
    assert "PostMessage" not in capture
    assert "Send-ClientMouseMove $window $point.X $point.Y" in capture
    assert "SendInput" not in capture
    assert "mouse_event" not in capture


def test_capture_asserts_product_chrome_hit_test_semantics() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")

    native_hit_test = capture[
        capture.index("function Assert-NativeHitTest") :
        capture.index("function Send-ClientMouseButton")
    ]
    assert '"chrome.minimize" { 1 }' in native_hit_test
    assert '"chrome.maximize" { 9 }' in native_hit_test
    assert '"chrome.close" { 1 }' in native_hit_test


def test_capture_click_spans_presented_frames() -> None:
    capture = (
        REPO_ROOT
        / "tools/ui_visual/capture_project_manager_visual_preview.ps1"
    ).read_text(encoding="utf-8")
    click = capture[
        capture.index('"click" {') : capture.index("default {", capture.index('"click" {'))
    ]

    mouse_down = click.index("Send-ClientMouseButton $window $point.X $point.Y $true")
    presented = click.index("Wait-PresentedFrame")
    mouse_up = click.index("Send-ClientMouseButton $window $point.X $point.Y $false")
    assert mouse_down < presented < mouse_up


def test_preview_capture_marker_is_app_private_and_present_gated() -> None:
    main = (REPO_ROOT / "editor-app/main.cpp").read_text(encoding="utf-8")
    render_path = (
        REPO_ROOT / "editor-app/app/manager/project_manager_render_path.cpp"
    ).read_text(encoding="utf-8")
    surface_route = (
        REPO_ROOT / "editor-app/app/manager/project_manager_surface_route.cpp"
    ).read_text(encoding="utf-8")
    surface_route_header = (
        REPO_ROOT / "editor-app/app/manager/project_manager_surface_route.h"
    ).read_text(encoding="utf-8")

    assert "--pm-visual-preview-capture-sync" in main
    assert "chromeInset, !visualPreviewCaptureSync" in render_path
    assert "if (executeWindowChromeCommands)" in surface_route
    assert "DUCT_PM_VISUAL_FRAME_READY version=1 frame=" in render_path
    assert "target.clientRect.min.x" in render_path
    assert "dgui::DguiRect clientRect{}" in surface_route_header
    present = render_path[render_path.index("ProjectManagerRenderPath::PresentRenderFrame") :]
    assert present.index("present.IsOk()") < present.index("DUCT_PM_VISUAL_FRAME_READY")
