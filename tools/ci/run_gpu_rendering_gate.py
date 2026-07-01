#!/usr/bin/env python3
"""Run the required strict GPU rendering gate from a manifest."""

import argparse
import json
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path


class GateConfigError(RuntimeError):
    pass


class GateFailure(RuntimeError):
    pass


@dataclass(frozen=True)
class TargetSpec:
    name: str
    artifacts_on_failure: bool = False


@dataclass(frozen=True)
class GateManifest:
    required_targets: list[TargetSpec]
    artifact_directory: Path


@dataclass(frozen=True)
class DiscoveredTest:
    name: str
    disabled: bool = False


@dataclass(frozen=True)
class GTestSummary:
    tests: int = 0
    failures: int = 0
    disabled: int = 0
    skipped: int = 0


@dataclass
class TestResult:
    name: str
    target: TargetSpec
    returncode: int
    stdout_path: Path
    xml_path: Path
    summary: GTestSummary = field(default_factory=GTestSummary)


def load_manifest(path: Path) -> GateManifest:
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise GateConfigError(f"{path}: failed to read manifest: {exc}") from exc

    if raw.get("schemaVersion") != 1:
        raise GateConfigError(f"{path}: schemaVersion must be 1")

    required_targets_raw = raw.get("requiredTargets")
    if not isinstance(required_targets_raw, list) or not required_targets_raw:
        raise GateConfigError(f"{path}: requiredTargets must be a non-empty list")

    targets: list[TargetSpec] = []
    seen: set[str] = set()
    for index, item in enumerate(required_targets_raw):
        if isinstance(item, str):
            name = item
            artifacts_on_failure = False
        elif isinstance(item, dict):
            name = item.get("name")
            artifacts_on_failure = bool(item.get("artifactsOnFailure", False))
        else:
            raise GateConfigError(f"{path}: requiredTargets[{index}] must be string or object")

        if not isinstance(name, str) or not name:
            raise GateConfigError(f"{path}: requiredTargets[{index}].name must be non-empty")
        if name in seen:
            raise GateConfigError(f"{path}: duplicate required target {name}")
        seen.add(name)
        targets.append(TargetSpec(name=name, artifacts_on_failure=artifacts_on_failure))

    artifact_directory_raw = raw.get(
        "artifactDirectory",
        "build/debug-vcpkg-gpu/gpu-rendering-artifacts",
    )
    if not isinstance(artifact_directory_raw, str) or not artifact_directory_raw:
        raise GateConfigError(f"{path}: artifactDirectory must be a non-empty string")

    return GateManifest(
        required_targets=targets,
        artifact_directory=Path(artifact_directory_raw),
    )


def _property_is_truthy(value: object) -> bool:
    if isinstance(value, bool):
        return value
    if isinstance(value, (int, float)):
        return value != 0
    if isinstance(value, str):
        return value.strip().lower() not in {"", "0", "false", "off", "no", "notfound"}
    return value is not None


def _test_disabled(properties: object) -> bool:
    if isinstance(properties, dict):
        return _property_is_truthy(properties.get("DISABLED")) or _property_is_truthy(
            properties.get("Disabled")
        )
    if isinstance(properties, list):
        for prop in properties:
            if not isinstance(prop, dict):
                continue
            name = str(prop.get("name", "")).upper()
            if name == "DISABLED" and _property_is_truthy(prop.get("value")):
                return True
    return False


def parse_ctest_show_only(data: dict) -> list[DiscoveredTest]:
    tests_raw = data.get("tests")
    if not isinstance(tests_raw, list):
        raise GateFailure("ctest show-only JSON did not contain a tests list")

    tests: list[DiscoveredTest] = []
    for test in tests_raw:
        if not isinstance(test, dict):
            continue
        name = test.get("name")
        if not isinstance(name, str) or not name:
            continue
        tests.append(
            DiscoveredTest(
                name=name,
                disabled=_test_disabled(test.get("properties")),
            )
        )
    return tests


def plan_required_tests(
    manifest: GateManifest,
    discovered_tests: list[DiscoveredTest],
) -> dict[TargetSpec, list[DiscoveredTest]]:
    plan: dict[TargetSpec, list[DiscoveredTest]] = {}

    for target in manifest.required_targets:
        prefix = f"{target.name}::"
        matches = [test for test in discovered_tests if test.name.startswith(prefix)]
        if not matches:
            raise GateFailure(f"No CTest entries discovered for required target {target.name}")
        disabled = [test.name for test in matches if test.disabled]
        if disabled:
            raise GateFailure(
                f"Required target {target.name} has disabled CTest entries: {', '.join(disabled)}"
            )
        plan[target] = matches

    return plan


def parse_gtest_xml(path: Path) -> GTestSummary:
    if not path.is_file():
        return GTestSummary()

    root = ET.parse(path).getroot()
    if root.tag in {"testsuites", "testsuite"}:
        tests = int(root.attrib.get("tests", "0") or "0")
        failures = int(root.attrib.get("failures", "0") or "0")
        disabled = int(root.attrib.get("disabled", "0") or "0")
        skipped_attr = root.attrib.get("skipped")
        skipped = (
            int(skipped_attr or "0")
            if skipped_attr is not None
            else sum(1 for _ in root.iter("skipped"))
        )
        return GTestSummary(
            tests=tests,
            failures=failures,
            disabled=disabled,
            skipped=skipped,
        )

    tests = failures = disabled = 0
    skipped = sum(1 for _ in root.iter("skipped"))
    return GTestSummary(tests=tests, failures=failures, disabled=disabled, skipped=skipped)


def verify_failure_artifacts(target: TargetSpec, artifact_dir: Path) -> None:
    if not target.artifacts_on_failure:
        return
    artifact_roots = [artifact_dir / "actual", artifact_dir / "diff", artifact_dir / "metadata"]
    files = [
        path
        for root in artifact_roots
        if root.exists()
        for path in root.rglob("*")
        if path.is_file()
    ]
    if not files:
        raise GateFailure(
            f"{target.name} failed but did not produce required failure artifacts in {artifact_dir}"
        )


def _safe_name(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", name)


def _run(
    args: list[str],
    *,
    cwd: Path,
    env: dict[str, str] | None = None,
) -> subprocess.CompletedProcess[str]:
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    return subprocess.run(
        args,
        cwd=cwd,
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        env=merged_env,
    )


def discover_ctest_tests(preset: str, cwd: Path) -> list[DiscoveredTest]:
    result = _run(["ctest", "--show-only=json-v1", "--preset", preset], cwd=cwd)
    if result.returncode != 0:
        raise GateFailure(result.stdout)
    try:
        data = json.loads(result.stdout)
    except json.JSONDecodeError as exc:
        raise GateFailure(f"Failed to parse ctest show-only JSON: {exc}") from exc
    return parse_ctest_show_only(data)


def run_test(
    test: DiscoveredTest,
    *,
    target: TargetSpec,
    preset: str,
    artifact_dir: Path,
    cwd: Path,
) -> TestResult:
    logs_dir = artifact_dir / "logs"
    xml_dir = artifact_dir / "gtest-xml"
    logs_dir.mkdir(parents=True, exist_ok=True)
    xml_dir.mkdir(parents=True, exist_ok=True)

    safe_name = _safe_name(test.name)
    stdout_path = logs_dir / f"{safe_name}.log"
    xml_path = xml_dir / f"{safe_name}.xml"
    result = _run(
        [
            "ctest",
            "--preset",
            preset,
            "--output-on-failure",
            "--no-tests=error",
            "-R",
            f"^{re.escape(test.name)}$",
        ],
        cwd=cwd,
        env={"GTEST_OUTPUT": f"xml:{xml_path}"},
    )
    stdout_path.write_text(result.stdout, encoding="utf-8")
    summary = parse_gtest_xml(xml_path)
    return TestResult(
        name=test.name,
        target=target,
        returncode=result.returncode,
        stdout_path=stdout_path,
        xml_path=xml_path,
        summary=summary,
    )


def enforce_results(results: list[TestResult], *, strict_no_skips: bool, artifact_dir: Path) -> None:
    failures: list[str] = []
    for result in results:
        has_xml = result.xml_path.is_file()
        if result.returncode != 0:
            failures.append(f"{result.name}: ctest returned {result.returncode}")
            try:
                verify_failure_artifacts(result.target, artifact_dir)
            except GateFailure as exc:
                failures.append(str(exc))
        if not has_xml:
            failures.append(f"{result.name}: did not produce GTest XML at {result.xml_path}")
        elif result.summary.tests <= 0:
            failures.append(f"{result.name}: reported zero GTest tests in {result.xml_path}")
        if result.summary.disabled:
            failures.append(f"{result.name}: reported {result.summary.disabled} disabled test(s)")
        if strict_no_skips and result.summary.skipped:
            failures.append(f"{result.name}: reported {result.summary.skipped} skipped test(s)")

    if failures:
        raise GateFailure("\n".join(failures))


def run_gate(
    *,
    preset: str,
    manifest: GateManifest,
    cwd: Path,
    strict_no_skips: bool,
) -> None:
    artifact_dir = cwd / manifest.artifact_directory
    artifact_dir.mkdir(parents=True, exist_ok=True)

    discovered_tests = discover_ctest_tests(preset, cwd)
    test_plan = plan_required_tests(manifest, discovered_tests)

    results: list[TestResult] = []
    for target, tests in test_plan.items():
        for test in tests:
            print(f"[gpu-gate] {test.name}", flush=True)
            results.append(
                run_test(
                    test,
                    target=target,
                    preset=preset,
                    artifact_dir=artifact_dir,
                    cwd=cwd,
                )
            )

    enforce_results(results, strict_no_skips=strict_no_skips, artifact_dir=artifact_dir)
    print(f"[gpu-gate] passed {len(results)} CTest case(s)", flush=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preset", default="debug-gpu")
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--cwd", type=Path, default=Path.cwd())
    parser.add_argument("--strict-no-skips", action="store_true")
    args = parser.parse_args(argv)

    try:
        manifest = load_manifest(args.manifest)
        run_gate(
            preset=args.preset,
            manifest=manifest,
            cwd=args.cwd,
            strict_no_skips=args.strict_no_skips,
        )
    except (GateConfigError, GateFailure) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
