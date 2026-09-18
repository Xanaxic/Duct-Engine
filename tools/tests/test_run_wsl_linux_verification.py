from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_PATH = REPO_ROOT / "tools" / "run_wsl_linux_verification.ps1"


def _powershell() -> str | None:
    return shutil.which("pwsh") or shutil.which("powershell")


def _generate_verification_script(tmp_path: Path, *, headless: bool) -> str:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to render the WSL verification script")

    headless_literal = "true" if headless else "false"
    driver = tmp_path / "render_verification_script.ps1"
    driver.write_text(
        "\n".join(
            [
                "$ErrorActionPreference = 'Stop'",
                "$parseErrors = $null",
                f"$ast = [System.Management.Automation.Language.Parser]::ParseFile('{SCRIPT_PATH}', "
                "[ref]$null, [ref]$parseErrors)",
                "if ($parseErrors.Count -gt 0) { Write-Error $parseErrors[0].Message; exit 1 }",
                "$function = $ast.Find({ param($node) $node -is "
                "[System.Management.Automation.Language.FunctionDefinitionAst] -and "
                "$node.Name -eq 'New-LinuxVerificationScript' }, $true)",
                "if ($null -eq $function) { Write-Error 'New-LinuxVerificationScript was not found'; exit 1 }",
                ". ([scriptblock]::Create($function.Extent.Text))",
                "$Parallel = 2",
                "$LinkParallel = 1",
                "New-LinuxVerificationScript -Repo \"'repo'\" -BuildDir \"'build'\" -CompilerExe 'clang++' "
                f"-ConfigurePreset 'preset' -Headless:${headless_literal}",
            ]
        )
        + "\n",
        encoding="utf-8",
    )

    result = subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(driver)],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    assert "__" not in result.stdout
    return result.stdout


def test_sanitizer_script_exports_headless_video_driver(tmp_path: Path) -> None:
    headless = _generate_verification_script(tmp_path, headless=True)
    assert "export SDL_VIDEODRIVER=dummy" in headless
    assert headless.index("SDL_VIDEODRIVER") < headless.index("run_stage unit-tests")

    portability = _generate_verification_script(tmp_path, headless=False)
    assert "SDL_VIDEODRIVER" not in portability


def test_headless_unit_run_excludes_window_dependent_targets(tmp_path: Path) -> None:
    headless = _generate_verification_script(tmp_path, headless=True)
    assert (
        '-E "duct_test_sdl3_event_converter|duct_test_imgui_viewport_backend|'
        'duct_test_application_resource_root|duct_test_editor_product_ui_host"' in headless
    )
    assert "-L unit -E" in headless

    portability = _generate_verification_script(tmp_path, headless=False)
    assert "duct_test_sdl3_event_converter" not in portability


def test_stage_runner_reports_every_phase_and_fails_nonzero(tmp_path: Path) -> None:
    script = _generate_verification_script(tmp_path, headless=True)

    for stage in (
        "configure",
        "build",
        "shader-validation",
        "include-boundaries",
        "build-graph-audit",
        "unit-tests",
        "integration-tests",
    ):
        assert f"run_stage {stage} " in script

    assert 'echo "[wsl-linux] stage summary:"' in script
    assert 'echo "[wsl-linux] stage FAIL exit=$stage_code: $stage_name" >&2' in script
    assert 'echo "[wsl-linux] one or more stages failed" >&2' in script
    assert "exit 1" in script
    assert script.count("--no-tests=error") == 2


def test_stage_runner_skips_dependent_stages_after_configure_or_build_failure(tmp_path: Path) -> None:
    script = _generate_verification_script(tmp_path, headless=False)

    assert "stage_blocked=0" in script
    assert 'echo "[wsl-linux] stage SKIP (configure/build failed): $stage_name"' in script
    assert 'stage_results+=("SKIP $stage_name")' in script
    assert "configure|build) stage_blocked=1 ;;" in script

    # The failure branch records the failure (keeping the final exit non-zero) before it blocks
    # every later stage; blocking only guards the later run_stage calls, not the summary.
    failure_branch = script.index("stage_failed=1")
    assert failure_branch < script.index("stage_blocked=1")
    assert failure_branch < script.index("run_stage shader-validation ")
    assert script.index("stage_blocked=0") < script.index("run_stage configure ")
