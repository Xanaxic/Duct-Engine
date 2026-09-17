from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
SAMPLER_PATH = REPO_ROOT / "tools" / "memory" / "sample_process_memory.ps1"
PWSH = shutil.which("pwsh")

pytestmark = pytest.mark.skipif(
    PWSH is None,
    reason="pwsh is not available; the external process sampler requires PowerShell",
)

SAMPLE_KEYS = {
    "wallClockMsUtc",
    "pid",
    "privateBytes",
    "workingSetBytes",
    "handleCount",
    "threadCount",
    "cpuTotalMs",
}
STATUS_KEYS = {"wallClockMsUtc", "pid", "status", "reason"}
SUMMARY_KEYS = {
    "wallClockMsUtc",
    "pid",
    "samples",
    "missingSamples",
    "writeFailures",
    "rotationCount",
    "endReason",
    "outputFiles",
}


def _sampler_command() -> list[str]:
    command = [PWSH, "-NoProfile"]
    if sys.platform == "win32":
        command += ["-ExecutionPolicy", "Bypass"]
    return [*command, "-File", str(SAMPLER_PATH)]


def _run_sampler(
    args: list[str], timeout_seconds: float = 60.0
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [*_sampler_command(), *args],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        timeout=timeout_seconds,
    )


def _start_target(sleep_seconds: float) -> subprocess.Popen[str]:
    return subprocess.Popen(
        [PWSH, "-NoProfile", "-Command", f"Start-Sleep -Milliseconds {int(sleep_seconds * 1000)}"],
        cwd=REPO_ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )


def _read_records(path: Path) -> list[dict[str, object]]:
    return [
        json.loads(line)
        for line in path.read_text(encoding="utf-8").splitlines()
        if line.strip()
    ]


def _wait_for_first_sample(path: Path, deadline_seconds: float = 30.0) -> list[dict[str, object]]:
    deadline = time.monotonic() + deadline_seconds
    while time.monotonic() < deadline:
        if path.exists():
            try:
                records = _read_records(path)
            except json.JSONDecodeError:
                time.sleep(0.1)
                continue
            if any(record.get("type") == "sample" for record in records):
                return records
        time.sleep(0.1)
    raise AssertionError("sampler did not record a sample before the target was stopped")


def _process_is_gone(process_id: int) -> bool:
    probe_command = (
        f"if (Get-Process -Id {process_id} -ErrorAction SilentlyContinue) "
        "{ exit 1 } else { exit 0 }"
    )
    probe = subprocess.run(
        [PWSH, "-NoProfile", "-Command", probe_command],
        capture_output=True,
        text=True,
    )
    return probe.returncode == 0


def _assert_sample_schema(sample: dict[str, object], process_id: int) -> None:
    assert SAMPLE_KEYS <= set(sample)
    assert sample["pid"] == process_id
    assert isinstance(sample["wallClockMsUtc"], int)
    assert sample["wallClockMsUtc"] > 0
    for key in ("privateBytes", "workingSetBytes", "handleCount", "threadCount"):
        value = sample[key]
        assert value is None or (isinstance(value, int) and value > 0), f"{key}={value!r}"
    assert sample["cpuTotalMs"] is None or isinstance(sample["cpuTotalMs"], (int, float))


def test_sampler_records_live_process_and_summary(tmp_path: Path) -> None:
    output_path = tmp_path / "process-live.jsonl"
    target = _start_target(30.0)
    try:
        result = _run_sampler(
            [
                "-ProcessId",
                str(target.pid),
                "-IntervalSeconds",
                "0.2",
                "-SampleCount",
                "3",
                "-OutputPath",
                str(output_path),
            ]
        )
    finally:
        target.kill()
        target.wait(timeout=10)

    assert result.returncode == 0, result.stderr
    records = _read_records(output_path)
    samples = [record for record in records if record.get("type") == "sample"]
    assert len(samples) == 3
    for sample in samples:
        _assert_sample_schema(sample, target.pid)
    if sys.platform == "win32":
        assert all(sample["privateBytes"] is not None for sample in samples)

    timestamps = [sample["wallClockMsUtc"] for sample in samples]
    assert timestamps == sorted(timestamps)

    summary = records[-1]
    assert summary["type"] == "summary"
    assert SUMMARY_KEYS <= set(summary)
    assert summary["pid"] == target.pid
    assert summary["samples"] == 3
    assert summary["missingSamples"] == 0
    assert summary["endReason"] == "sample-count-reached"
    assert summary["firstSampleWallClockMsUtc"] == timestamps[0]
    assert summary["lastSampleWallClockMsUtc"] == timestamps[-1]
    assert {Path(path).name for path in summary["outputFiles"]} == {output_path.name}


def test_sampler_reports_target_exit_during_observation(tmp_path: Path) -> None:
    output_path = tmp_path / "process-exit.jsonl"
    target = _start_target(60.0)
    sampler_args = [
        "-ProcessId",
        str(target.pid),
        "-IntervalSeconds",
        "0.2",
        "-OutputPath",
        str(output_path),
    ]
    sampler = subprocess.Popen(
        [*_sampler_command(), *sampler_args],
        cwd=REPO_ROOT,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    stderr = ""
    try:
        _wait_for_first_sample(output_path)
        target.kill()
        target.wait(timeout=10)
        _, stderr = sampler.communicate(timeout=30)
    finally:
        if sampler.poll() is None:
            sampler.kill()
            sampler.wait(timeout=10)
        if target.poll() is None:
            target.kill()
            target.wait(timeout=10)

    assert sampler.returncode == 0, stderr
    records = _read_records(output_path)
    samples = [record for record in records if record.get("type") == "sample"]
    statuses = [record for record in records if record.get("type") == "status"]
    assert samples
    exited = [status for status in statuses if status.get("status") == "exited"]
    assert exited
    assert STATUS_KEYS <= set(exited[-1])
    assert exited[-1]["pid"] == target.pid
    assert exited[-1]["reason"] == "process-exited"

    summary = records[-1]
    assert summary["type"] == "summary"
    assert summary["samples"] == len(samples)
    assert summary["missingSamples"] == len(statuses)
    assert summary["endReason"] == "process-exited"


def test_sampler_rotates_output_at_size_cap(tmp_path: Path) -> None:
    output_path = tmp_path / "process-rotate.jsonl"
    rotated_path = tmp_path / "process-rotate.1.jsonl"
    target = _start_target(30.0)
    try:
        result = _run_sampler(
            [
                "-ProcessId",
                str(target.pid),
                "-IntervalSeconds",
                "0.1",
                "-SampleCount",
                "8",
                "-MaxFileBytes",
                "320",
                "-OutputPath",
                str(output_path),
            ]
        )
    finally:
        target.kill()
        target.wait(timeout=10)

    assert result.returncode == 0, result.stderr
    assert output_path.exists()
    assert rotated_path.exists()
    rotated_records = _read_records(rotated_path)
    active_records = _read_records(output_path)
    all_records = rotated_records + active_records

    timestamps = [
        record["wallClockMsUtc"] for record in all_records if record.get("type") == "sample"
    ]
    assert timestamps == sorted(timestamps)

    summary = active_records[-1]
    assert summary["type"] == "summary"
    assert summary["samples"] == 8
    assert summary["missingSamples"] == 0
    assert summary["rotationCount"] >= 1
    assert summary["endReason"] == "sample-count-reached"
    assert {Path(path).name for path in summary["outputFiles"]} == {
        output_path.name,
        rotated_path.name,
    }


def test_sampler_reports_unobservable_target_and_exits_nonzero(tmp_path: Path) -> None:
    output_path = tmp_path / "process-missing.jsonl"
    target = _start_target(0.1)
    target.wait(timeout=30)
    if not _process_is_gone(target.pid):
        pytest.skip("target PID was reused before the sampler could run")

    result = _run_sampler(["-ProcessId", str(target.pid), "-OutputPath", str(output_path)])

    assert result.returncode == 2, result.stderr
    records = _read_records(output_path)
    status = records[0]
    assert status["type"] == "status"
    assert STATUS_KEYS <= set(status)
    assert status["status"] == "exited"
    assert status["reason"] == "process-not-found"
    summary = records[-1]
    assert summary["type"] == "summary"
    assert summary["samples"] == 0
    assert summary["missingSamples"] == 1
    assert summary["endReason"] == "process-exited"


def test_sampler_reports_unwritable_output_path(tmp_path: Path) -> None:
    blocker = tmp_path / "not-a-directory"
    blocker.write_text("block", encoding="utf-8")

    result = _run_sampler(
        ["-ProcessId", str(os.getpid()), "-OutputPath", str(blocker / "out.jsonl")]
    )

    assert result.returncode == 3
    assert "cannot open output file" in result.stderr


def test_sampler_default_output_path_uses_verification_directory() -> None:
    output_directory = REPO_ROOT / "build" / "verification" / "memory-observation"
    pattern = f"process-{os.getpid()}-*.jsonl"
    try:
        result = _run_sampler(["-ProcessId", str(os.getpid()), "-SampleCount", "1"])
        assert result.returncode == 0, result.stderr

        created = sorted(output_directory.glob(pattern), key=lambda path: path.stat().st_mtime_ns)
        assert created
        records = _read_records(created[-1])
        assert records[0]["type"] == "sample"
        _assert_sample_schema(records[0], os.getpid())
        summary = records[-1]
        assert summary["type"] == "summary"
        assert summary["endReason"] == "sample-count-reached"
    finally:
        for path in output_directory.glob(pattern):
            path.unlink(missing_ok=True)
        for path in output_directory.glob(f"process-{os.getpid()}-*.1.jsonl"):
            path.unlink(missing_ok=True)
