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


def _run_watchdog_command(shell: str, command: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", command],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def _watchdog_command(shell: str, log_directory: Path, child_command: str) -> str:
    return (
        f"& '{SCRIPT_PATH}' @("
        "'-TimeoutSeconds','30',"
        "'-IdleTimeoutSeconds','10',"
        f"'-LogDirectory','{log_directory}',"
        "'--',"
        f"'{shell}','-NoProfile','-Command','{child_command}'"
        "); exit $LASTEXITCODE"
    )


@pytest.mark.parametrize("relative_logs", [True, False])
def test_run_with_watchdog_uses_shell_location_for_logs_and_child(
    tmp_path: Path, relative_logs: bool
) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    shell_directory = tmp_path / "shell location"
    process_directory = tmp_path / "process location"
    shell_directory.mkdir()
    process_directory.mkdir()
    log_directory = shell_directory / "logs"
    log_argument = Path("logs") if relative_logs else log_directory
    child_command = (
        "[Console]::WriteLine([System.Environment]::CurrentDirectory); "
        '[Console]::Error.WriteLine("stderr-marker")'
    )
    command = (
        f"[System.Environment]::CurrentDirectory = '{process_directory}'; "
        f"Set-Location -LiteralPath '{shell_directory}'; "
        + _watchdog_command(shell, log_argument, child_command)
    )

    result = _run_watchdog_command(shell, command)

    assert result.returncode == 0, result.stdout + result.stderr
    stdout_logs = list(log_directory.glob("*.out.log"))
    stderr_logs = list(log_directory.glob("*.err.log"))
    assert len(stdout_logs) == 1
    assert len(stderr_logs) == 1
    assert stdout_logs[0].read_text(encoding="utf-8").strip() == str(shell_directory)
    assert stderr_logs[0].read_text(encoding="utf-8").strip() == "stderr-marker"
    assert not (process_directory / "logs").exists()


def test_run_with_watchdog_propagates_child_failure_exit_code(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    result = _run_watchdog_command(shell, _watchdog_command(shell, tmp_path, "exit 7"))

    assert result.returncode == 7, result.stdout + result.stderr


def test_run_with_watchdog_reports_total_timeout_exit_code(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    command = (
        f"& '{SCRIPT_PATH}' @("
        "'-TimeoutSeconds','2',"
        "'-IdleTimeoutSeconds','2',"
        f"'-LogDirectory','{tmp_path}',"
        "'--',"
        f"'{shell}','-NoProfile','-Command','Start-Sleep -Seconds 60'"
        "); exit $LASTEXITCODE"
    )

    result = _run_watchdog_command(shell, command)

    assert result.returncode == 124, result.stdout + result.stderr
    assert "timeout after" in result.stdout


def test_run_with_watchdog_reports_idle_timeout_exit_code(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    command = (
        f"& '{SCRIPT_PATH}' @("
        "'-TimeoutSeconds','60',"
        "'-IdleTimeoutSeconds','1',"
        f"'-LogDirectory','{tmp_path}',"
        "'--',"
        f"'{shell}','-NoProfile','-Command','Start-Sleep -Seconds 60'"
        "); exit $LASTEXITCODE"
    )

    result = _run_watchdog_command(shell, command)

    assert result.returncode == 125, result.stdout + result.stderr
    assert "no output for" in result.stdout


def test_run_with_watchdog_pipeline_output_is_capturable(tmp_path: Path) -> None:
    shell = _powershell()
    if shell is None:
        pytest.skip("PowerShell is required to exercise run_with_watchdog.ps1")

    tee_log = tmp_path / "watchdog-tee.log"
    command = (
        f"& '{SCRIPT_PATH}' @("
        "'-TimeoutSeconds','30',"
        "'-IdleTimeoutSeconds','10',"
        f"'-LogDirectory','{tmp_path}',"
        "'--',"
        f"'{shell}','-NoProfile','-Command','exit 0'"
        f") | Tee-Object -FilePath '{tee_log}'; exit $LASTEXITCODE"
    )

    result = _run_watchdog_command(shell, command)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "[watchdog] exit=0" in tee_log.read_text(encoding="utf-8")
