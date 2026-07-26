"""Tests for bounded CMake configure retries in hosted Linux CI."""

from __future__ import annotations

import importlib.util
import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "ci" / "run_cmake_configure_with_retry.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("run_cmake_configure_with_retry", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def test_recognizes_transient_vcpkg_http_failure() -> None:
    module = _load_module()
    output = """
Downloading https://gitlab.example/archive.tar.gz
error: curl operation failed with response code 504.
error: Reached maximum number of attempts, won't retry download
CMake Error at scripts/cmake/vcpkg_download_distfile.cmake:136 (message):
"""

    assert module.is_transient_vcpkg_download_failure(output) is True


def test_recognizes_transient_vcpkg_dns_failure() -> None:
    module = _load_module()
    output = """
error: Reached maximum number of attempts, won't retry download
curl: (6) Could not resolve host: example.invalid
vcpkg_download_distfile
"""

    assert module.is_transient_vcpkg_download_failure(output) is True


def test_rejects_deterministic_build_failure() -> None:
    module = _load_module()
    output = """
CMake Error at CMakeLists.txt:42 (message):
  Required target is missing.
"""

    assert module.is_transient_vcpkg_download_failure(output) is False


def test_rejects_unrelated_http_status() -> None:
    module = _load_module()
    output = "Application integration test expected HTTP status code 503."

    assert module.is_transient_vcpkg_download_failure(output) is False


def test_cli_retries_transient_failure_on_same_process_host(tmp_path: Path) -> None:
    attempt_file = tmp_path / "attempts.txt"
    command_script = tmp_path / "transient_then_success.py"
    command_script.write_text(
        """
import pathlib
import sys

attempt_file = pathlib.Path(sys.argv[1])
attempt = int(attempt_file.read_text() or "0") + 1 if attempt_file.exists() else 1
attempt_file.write_text(str(attempt))
if attempt == 1:
    print("error: curl operation failed with response code 504.")
    print("error: Reached maximum number of attempts, won't retry download")
    print("vcpkg_download_distfile")
    raise SystemExit(1)
print("configure succeeded")
""".lstrip(),
        encoding="utf-8",
    )

    result = subprocess.run(
        [
            sys.executable,
            str(MODULE_PATH),
            "--max-attempts",
            "2",
            "--initial-delay-seconds",
            "0",
            "--",
            sys.executable,
            str(command_script),
            str(attempt_file),
        ],
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )

    assert result.returncode == 0
    assert attempt_file.read_text(encoding="utf-8") == "2"
    assert "Recognized a transient vcpkg download failure" in result.stdout


def test_cli_does_not_retry_deterministic_failure(tmp_path: Path) -> None:
    attempt_file = tmp_path / "attempts.txt"
    command_script = tmp_path / "deterministic_failure.py"
    command_script.write_text(
        """
import pathlib
import sys

attempt_file = pathlib.Path(sys.argv[1])
attempt = int(attempt_file.read_text() or "0") + 1 if attempt_file.exists() else 1
attempt_file.write_text(str(attempt))
print("CMake Error: required target is missing")
raise SystemExit(1)
""".lstrip(),
        encoding="utf-8",
    )

    result = subprocess.run(
        [
            sys.executable,
            str(MODULE_PATH),
            "--max-attempts",
            "2",
            "--initial-delay-seconds",
            "0",
            "--",
            sys.executable,
            str(command_script),
            str(attempt_file),
        ],
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )

    assert result.returncode == 1
    assert attempt_file.read_text(encoding="utf-8") == "1"
    assert "not retrying" in result.stdout
