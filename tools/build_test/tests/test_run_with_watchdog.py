from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()
SCRIPT_PATH = REPO_ROOT / "tools" / "run_with_watchdog.ps1"


def _powershell() -> str | None:
    return shutil.which("pwsh") or shutil.which("powershell")


def test_run_with_watchdog_accepts_array_splatted_timeout_options() -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    command = (
        f"& '{SCRIPT_PATH}' @("
        "'-TimeoutSeconds','30',"
        "'-IdleTimeoutSeconds','10',"
        "'--',"
        f"'{shell}',"
        "'-NoProfile',"
        "'-Command',"
        "'exit 0'"
        ")"
    )

    result = subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", command],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    assert "timeout=30s idle-timeout=10s" in result.stdout


def test_run_with_watchdog_forwards_script_parameters_without_extra_separator(
    tmp_path: Path,
) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    child_script = tmp_path / "child.ps1"
    child_script.write_text(
        """
param([string]$Value)
if ($Value -ne 'ok') {
    Write-Error "unexpected value: $Value"
    exit 7
}
""".lstrip(),
        encoding="utf-8",
    )

    command = f"& '{SCRIPT_PATH}' -- '{child_script}' -Value ok"
    result = subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", command],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )

    assert result.returncode == 0, result.stdout + result.stderr
