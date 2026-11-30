#!/usr/bin/env python3
"""Run the existing Forward GPU case in separate cold, warm, and recovery processes."""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET

from run_gpu_rendering_gate import resolve_ctest_executable


TARGETS = {
    "vulkan": "duct_test_forward_transparency",
    "d3d12": "duct_test_d3d12_forward_pipeline",
}
CASE = "ForwardPipelineDiskCache.RendersAndRetiresRealGraphicsAndComputePipelines"


def require(condition: bool, detail: str) -> None:
    if not condition:
        raise RuntimeError(detail)


def run_case(
    repo: Path, ctest: Path, backend: str, directory: Path, stage: str,
    *, discard: str = "", expect_d3d12_seed_rejection: bool = False,
) -> dict:
    directory.mkdir(parents=True, exist_ok=True)
    log_path = directory / f"{stage}.log"
    xml_path = directory / f"{stage}.xml"
    evidence = directory / f"{stage}-evidence"
    evidence.mkdir()
    env = os.environ.copy()
    for name in ("GTEST_FILTER", "GTEST_TOTAL_SHARDS", "GTEST_SHARD_INDEX", "CTEST_PARALLEL_LEVEL"):
        env.pop(name, None)
    env.update({
        "GTEST_OUTPUT": f"xml:{xml_path}",
        "DUCT_PSO_TEST_OUTPUT": str(directory),
        "DUCT_PSO_TEST_STAGE": stage,
        "DUCT_GPU_GATE_CASE_ARTIFACT_DIR": str(evidence),
    })
    print(f"{backend}: {directory.name}/{stage}", flush=True)
    begin = time.monotonic_ns()
    with log_path.open("wb") as output:
        result = subprocess.run(
            [str(ctest), "--preset", "debug-gpu", "-V", "--no-tests=error", "-R",
             f"^{re.escape(TARGETS[backend] + '::' + CASE)}$"],
            cwd=repo, env=env, stdout=output, stderr=subprocess.STDOUT, check=False,
            timeout=240,
        )
    require(result.returncode == (8 if expect_d3d12_seed_rejection else 0),
            f"{stage}: unexpected CTest exit {result.returncode}; see {log_path}")
    actual = ET.parse(xml_path).getroot()
    cases = list(actual.iter("testcase"))
    require(len(cases) == 1 and
            f"{cases[0].get('classname')}.{cases[0].get('name')}" == CASE and
            all(cases[0].find(tag) is None for tag in ("error", "skipped")) and
            len(cases[0].findall("failure")) == int(expect_d3d12_seed_rejection),
            f"{stage}: did not execute the exact registered case; see {xml_path}")
    text = log_path.read_text(encoding="utf-8", errors="replace")
    if stage.endswith("warm"):
        require("nativeSeedAccepted=1" in text, f"{stage}: native seed not accepted; see {log_path}")
        require("writeStatus=unchanged-or-unavailable" in text,
                f"{stage}: unchanged seed was rewritten; see {log_path}")
    if discard:
        require(discard in text, f"{stage}: missing discard reason {discard!r}; see {log_path}")
    if stage == "read-only":
        require("writeStatus=write-failed" in text,
                f"{stage}: directory unexpectedly accepted an atomic publication; see {log_path}")
    elif discard:
        require("writeStatus=published" in text,
                f"{stage}: healthy exit did not repair the file; see {log_path}")
    if not stage.startswith("timing-"):
        validation = (evidence / "metadata/validation.txt").read_text(encoding="utf-8")
        if expect_d3d12_seed_rejection:
            lines = validation.splitlines()
            failure = cases[0].find("failure").get("message", "")
            require(
                backend == "d3d12" and len(lines) == 2 and
                lines[0] == "backend=D3D12 finalized=1 policy=2 warnings=0 errors=1 corruption=0 dropped=0 overflow=0" and
                lines[1].startswith("[0] D3D12 message id=962: ID3D12Device1::CreatePipelineLibrary: ") and
                "Required validation diagnostics did not finalize cleanly" in failure and
                all(line in failure for line in lines) and
                "nativeSeedAccepted=0" in text and "CreatePipelineLibrary(seed) failed" in text,
                f"{stage}: unexpected failure in the explicit D3D12 invalid-seed injection; see {evidence}",
            )
        else:
            require("finalized=1" in validation and
                    "errors=0 corruption=0 dropped=0 overflow=0" in validation,
                    f"{stage}: validation failed; see {evidence}")
        if backend == "d3d12":
            require("D3D12 GPU-based validation enabled" in text,
                    f"{stage}: D3D12 GPU validation was not enabled")
    else:
        require("Validation layers enabled" not in text and "D3D12 debug layer enabled" not in text
                and "D3D12 GPU-based validation enabled" not in text,
                f"{stage}: validation was enabled during timing")
    metrics = json.loads((directory / f"{stage}.json").read_text(encoding="utf-8"))
    metrics["processWallNs"] = time.monotonic_ns() - begin
    metrics["ctestExit"] = result.returncode
    if expect_d3d12_seed_rejection:
        metrics["expectedD3d12ValidationMessage"] = 962
    trace = re.search(r"nativeSeedAccepted=([01]) seedBytes=([0-9]+)", text)
    metrics["nativeSeedAccepted"] = bool(trace and trace.group(1) == "1")
    metrics["seedBytes"] = int(trace.group(2)) if trace else 0
    payload = (directory / "cache" if stage == "read-only" else directory) / "pipelines.bin"
    metrics["fileBytes"] = payload.stat().st_size if payload.is_file() else 0
    return metrics


def compare(directory: Path, baseline: bytes, *stages: str) -> None:
    for stage in stages:
        require(baseline == (directory / f"{stage}.rgba8").read_bytes(),
                f"{directory}/{stage}: RGBA8 bytes differ from cold")

def native_header_rejected(original: bytes) -> bytes:
    content = bytearray(original)
    count = int.from_bytes(content[120:124], "little")
    offset = 168 + 32 * count
    content[offset:offset + 32] = bytes(32)
    content[136:168] = hashlib.sha256(content[:136] + content[168:]).digest()
    return bytes(content)


def run_read_only(repo: Path, ctest: Path, backend: str, root: Path, data: bytes) -> dict:
    cache = root / "cache"
    cache.mkdir(parents=True)
    file = cache / "pipelines.bin"
    file.write_bytes(data)
    identity = next(csv.reader(subprocess.check_output(
        ["whoami", "/user", "/fo", "csv", "/nh"], text=True).strip().splitlines()))[1]
    # FILE_GENERIC_WRITE on this directory only; no inherited ACLs or product cache changes.
    subprocess.run(["icacls", str(cache), "/deny", f"*{identity}:(W)"], check=True)
    try:
        row = run_case(repo, ctest, backend, root, "read-only",
                       expect_d3d12_seed_rejection=backend == "d3d12")
        require(file.read_bytes() == data, f"{backend}: failed publication changed the prior file")
    finally:
        subprocess.run(["icacls", str(cache), "/remove:d", f"*{identity}"], check=True)
    require(list(cache.iterdir()) == [file], f"{backend}: failed publication left a temp file")
    return row


def run_matrix(repo: Path, ctest: Path, backend: str, root: Path) -> dict:
    primary = root / "pair"
    cold = run_case(repo, ctest, backend, primary, "cold")
    file = primary / "pipelines.bin"
    baseline = (primary / "cold.rgba8").read_bytes()
    original = file.read_bytes()
    written = file.stat().st_mtime_ns
    warm = run_case(repo, ctest, backend, primary, "warm")
    compare(primary, baseline, "warm")
    require(file.stat().st_mtime_ns == written and file.read_bytes() == original,
            f"{backend}: a warm launch rewrote the original file")
    no_taa = run_case(repo, ctest, backend, primary, "start-taa-off")
    rows = {"cold": cold, "warm": warm, "taa-off": no_taa}
    for name, reason in (
        ("corrupt-payload", "checksum mismatch"),
        ("bad-header", "magic mismatch"),
        ("different-driver", "driver version mismatch"),
        ("native-header", "invalid Vulkan pipeline cache header" if backend == "vulkan"
         else "CreatePipelineLibrary(seed)"),
    ):
        sub = root / name
        sub.mkdir()
        content = bytearray(original)
        if name == "corrupt-payload":
            content[-1] ^= 1
        elif name == "bad-header":
            content[0] ^= 1
        elif name == "different-driver":
            content[32] ^= 1
            content[136:168] = hashlib.sha256(content[:136] + content[168:]).digest()
        else:
            content = native_header_rejected(original)
        (sub / "pipelines.bin").write_bytes(content)
        repair = run_case(repo, ctest, backend, sub, "repair", discard=reason,
                          expect_d3d12_seed_rejection=backend == "d3d12" and name == "native-header")
        repaired_warm = run_case(repo, ctest, backend, sub, "repair-warm")
        compare(sub, baseline, "repair", "repair-warm")
        rows[name] = {"repair": repair, "warm": repaired_warm}
    read_only = root / "read-only"
    rows["read-only"] = run_read_only(repo, ctest, backend, read_only,
                                     native_header_rejected(original))
    compare(read_only, baseline, "read-only")
    return rows


def run_timings(repo: Path, ctest: Path, backend: str, root: Path, runs: int) -> list[dict]:
    rows = []
    for index in range(runs):
        pair = root / f"timing-{index + 1}"
        disabled_dir = pair / "disabled"
        # Alternate order of the independent no-cache observation to limit run-order bias.
        if index % 2 == 0:
            disabled = run_case(repo, ctest, backend, disabled_dir, "timing-disabled")
        cold = run_case(repo, ctest, backend, pair, "timing-cold")
        warm = run_case(repo, ctest, backend, pair, "timing-warm")
        if index % 2 != 0:
            disabled = run_case(repo, ctest, backend, disabled_dir, "timing-disabled")
        baseline = (pair / "timing-cold.rgba8").read_bytes()
        compare(disabled_dir, baseline, "timing-disabled")
        compare(pair, baseline, "timing-warm")
        require(disabled["fileBytes"] == 0, f"{backend}: disabled timing published a cache")
        rows.append({"disabled": disabled, "cold": cold, "warm": warm})
    return rows


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new directory for logs, isolated caches and results")
    parser.add_argument("--backend", choices=(*TARGETS, "both"), default="both")
    parser.add_argument("--timing-pairs", type=int, default=0)
    parser.add_argument("--timing-only", action="store_true",
                        help="run timing pairs without running the validation matrix")
    args = parser.parse_args()
    require(args.timing_pairs >= 0, "timing pairs must be nonnegative")
    require(not args.timing_only or args.timing_pairs > 0,
            "--timing-only requires at least one --timing-pairs")
    repo = Path(__file__).resolve().parents[2]
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    ctest = resolve_ctest_executable(repo, Path("build/debug-msvc-ninja-gpu"))
    data = {}
    for backend in TARGETS if args.backend == "both" else [args.backend]:
        root = out / backend
        root.mkdir(exist_ok=False)
        data[backend] = {}
        if not args.timing_only:
            data[backend]["correctness"] = run_matrix(repo, ctest, backend, root)
        if args.timing_pairs:
            data[backend]["timing"] = run_timings(repo, ctest, backend, root, args.timing_pairs)
        (out / "summary.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
