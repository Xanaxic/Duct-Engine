#!/usr/bin/env python3
"""Run the required strict GPU rendering gate from a manifest."""

import argparse
import hashlib
import json
import os
import platform
import re
import subprocess
import sys
import uuid
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from pathlib import PurePosixPath


class GateConfigError(RuntimeError):
    pass


class GateFailure(RuntimeError):
    pass


@dataclass(frozen=True)
class FailureEvidenceContract:
    producer: str
    ready_stage: str
    required_files: tuple[PurePosixPath, ...]


@dataclass(frozen=True)
class TargetSpec:
    name: str
    failure_evidence: FailureEvidenceContract | None = None


@dataclass(frozen=True)
class GateManifest:
    required_targets: list[TargetSpec]
    build_directory: Path
    artifact_directory: Path


@dataclass(frozen=True)
class DiscoveredTest:
    name: str
    disabled: bool = False
    gtest_name: str | None = None


@dataclass(frozen=True)
class GTestSummary:
    tests: int = 0
    failures: int = 0
    errors: int = 0
    disabled: int = 0
    skipped: int = 0
    case_names: tuple[str, ...] = ()


@dataclass
class TestResult:
    name: str
    gtest_name: str
    target: TargetSpec
    returncode: int
    stdout_path: Path
    xml_path: Path
    case_directory: Path
    test_evidence_directory: Path
    metadata_path: Path
    xml_error: str | None = None
    xml_fresh: bool = False
    summary: GTestSummary = field(default_factory=GTestSummary)


@dataclass(frozen=True)
class InvocationContext:
    invocation_id: str
    directory: Path
    metadata_path: Path
    started_at_utc: str


def _required_non_empty_string(value: object, *, field_name: str, source: Path) -> str:
    if not isinstance(value, str) or not value:
        raise GateConfigError(f"{source}: {field_name} must be a non-empty string")
    return value


def _parse_evidence_path(value: object, *, field_name: str, source: Path) -> PurePosixPath:
    text = _required_non_empty_string(value, field_name=field_name, source=source)
    if "\\" in text:
        raise GateConfigError(f"{source}: {field_name} must use forward slashes")
    path = PurePosixPath(text)
    if path.is_absolute() or any(part in {"", ".", ".."} for part in path.parts):
        raise GateConfigError(
            f"{source}: {field_name} must be a normalized relative path without traversal"
        )
    return path


def _parse_manifest_directory(value: object, *, field_name: str, source: Path) -> Path:
    path = _parse_evidence_path(value, field_name=field_name, source=source)
    return Path(*path.parts)


def _parse_failure_evidence(
    value: object,
    *,
    field_name: str,
    source: Path,
) -> FailureEvidenceContract:
    if not isinstance(value, dict):
        raise GateConfigError(f"{source}: {field_name} must be an object")

    producer = _required_non_empty_string(
        value.get("producer"),
        field_name=f"{field_name}.producer",
        source=source,
    )
    ready_stage = _required_non_empty_string(
        value.get("readyStage"),
        field_name=f"{field_name}.readyStage",
        source=source,
    )
    required_files_raw = value.get("requiredFiles")
    if not isinstance(required_files_raw, list) or not required_files_raw:
        raise GateConfigError(f"{source}: {field_name}.requiredFiles must be a non-empty list")

    required_files = tuple(
        _parse_evidence_path(
            item,
            field_name=f"{field_name}.requiredFiles[{index}]",
            source=source,
        )
        for index, item in enumerate(required_files_raw)
    )
    if len(set(required_files)) != len(required_files):
        raise GateConfigError(f"{source}: {field_name}.requiredFiles contains duplicates")
    return FailureEvidenceContract(
        producer=producer,
        ready_stage=ready_stage,
        required_files=required_files,
    )


def load_manifest(path: Path) -> GateManifest:
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise GateConfigError(f"{path}: failed to read manifest: {exc}") from exc

    if raw.get("schemaVersion") != 2:
        raise GateConfigError(f"{path}: schemaVersion must be 2")

    required_targets_raw = raw.get("requiredTargets")
    if not isinstance(required_targets_raw, list) or not required_targets_raw:
        raise GateConfigError(f"{path}: requiredTargets must be a non-empty list")

    targets: list[TargetSpec] = []
    seen: set[str] = set()
    for index, item in enumerate(required_targets_raw):
        if isinstance(item, str):
            name = item
            failure_evidence = None
        elif isinstance(item, dict):
            name = item.get("name")
            if "artifactsOnFailure" in item:
                raise GateConfigError(
                    f"{path}: requiredTargets[{index}].artifactsOnFailure is obsolete; "
                    "use failureEvidence"
                )
            failure_evidence = (
                _parse_failure_evidence(
                    item["failureEvidence"],
                    field_name=f"requiredTargets[{index}].failureEvidence",
                    source=path,
                )
                if "failureEvidence" in item
                else None
            )
        else:
            raise GateConfigError(f"{path}: requiredTargets[{index}] must be string or object")

        if not isinstance(name, str) or not name:
            raise GateConfigError(f"{path}: requiredTargets[{index}].name must be non-empty")
        if name in seen:
            raise GateConfigError(f"{path}: duplicate required target {name}")
        seen.add(name)
        targets.append(TargetSpec(name=name, failure_evidence=failure_evidence))

    build_directory = _parse_manifest_directory(
        raw.get("buildDirectory"),
        field_name="buildDirectory",
        source=path,
    )
    artifact_directory = _parse_manifest_directory(
        raw.get("artifactDirectory"),
        field_name="artifactDirectory",
        source=path,
    )

    return GateManifest(
        required_targets=targets,
        build_directory=build_directory,
        artifact_directory=artifact_directory,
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
        # CTest replaces parameterized display suffixes with printed values. The
        # launcher command still contains the exact registered GTest identity.
        command = test.get("command")
        filters = (
            [
                arg.removeprefix("--gtest_filter=")
                for arg in command
                if isinstance(arg, str) and arg.startswith("--gtest_filter=")
            ]
            if isinstance(command, list)
            else []
        )
        gtest_name = (
            filters[0]
            if len(filters) == 1 and re.fullmatch(r"[A-Za-z0-9_/]+\.[A-Za-z0-9_/]+", filters[0])
            else None
        )
        tests.append(
            DiscoveredTest(
                name=name,
                disabled=_test_disabled(test.get("properties")),
                gtest_name=gtest_name,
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
        for test in matches:
            _required_gtest_name(test)
        plan[target] = matches

    return plan


def parse_gtest_xml(path: Path) -> GTestSummary:
    if not path.is_file():
        return GTestSummary()

    try:
        root = ET.parse(path).getroot()
    except (ET.ParseError, OSError, ValueError) as exc:
        raise GateFailure(f"{path}: malformed GTest XML: {exc}") from exc
    if root.tag not in {"testsuites", "testsuite"}:
        raise GateFailure(f"{path}: GTest XML root must be testsuites or testsuite")

    suites = [root] if root.tag == "testsuite" else list(root.findall("testsuite"))
    if root.tag == "testsuites":
        tests = int(root.attrib.get("tests", sum(int(s.attrib.get("tests", "0")) for s in suites)))
        failures = int(
            root.attrib.get("failures", sum(int(s.attrib.get("failures", "0")) for s in suites))
        )
        errors = int(
            root.attrib.get("errors", sum(int(s.attrib.get("errors", "0")) for s in suites))
        )
        disabled = int(
            root.attrib.get("disabled", sum(int(s.attrib.get("disabled", "0")) for s in suites))
        )
    else:
        tests = int(root.attrib.get("tests", "0") or "0")
        failures = int(root.attrib.get("failures", "0") or "0")
        errors = int(root.attrib.get("errors", "0") or "0")
        disabled = int(root.attrib.get("disabled", "0") or "0")

    skipped_attr = root.attrib.get("skipped")
    skipped = (
        int(skipped_attr or "0")
        if skipped_attr is not None
        else sum(1 for _ in root.iter("skipped"))
    )
    case_names: list[str] = []
    for suite in suites:
        suite_name = suite.attrib.get("name", "")
        for case in suite.findall("testcase"):
            case_name = case.attrib.get("name", "")
            case_class = case.attrib.get("classname") or suite_name
            if case_class and case_name:
                case_names.append(f"{case_class}.{case_name}")
            elif case_name:
                case_names.append(case_name)

    return GTestSummary(
        tests=tests,
        failures=failures,
        errors=errors,
        disabled=disabled,
        skipped=skipped,
        case_names=tuple(case_names),
    )


def _identity_component(name: str) -> str:
    slug = re.sub(r"[^A-Za-z0-9_.-]+", "_", name).strip("._-") or "unnamed"
    digest = hashlib.sha256(name.encode("utf-8")).hexdigest()[:10]
    return f"{slug[:32]}--{digest}"


def _utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def _write_json(path: Path, payload: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".tmp-{uuid.uuid4().hex[:8]}")
    temporary.write_text(
        json.dumps(payload, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    temporary.replace(path)


def _required_gtest_name(test: DiscoveredTest) -> str:
    if test.gtest_name is None:
        raise GateFailure(f"{test.name}: CTest command requires one exact --gtest_filter")
    return test.gtest_name


def _read_producer_state(path: Path) -> dict:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise GateFailure(f"{path}: failed to read failure-evidence producer state: {exc}") from exc
    if not isinstance(value, dict):
        raise GateFailure(f"{path}: failure-evidence producer state must be an object")
    return value


def verify_failure_evidence(result: TestResult) -> None:
    contract = result.target.failure_evidence
    if contract is None:
        return

    # A crash, missing/malformed XML, or zero-test launch failure cannot promise that test-owned
    # capture code ran. Runner stdout and case metadata are the authoritative evidence at that layer.
    if result.xml_error is not None or result.summary.tests <= 0:
        return

    producer_path = result.test_evidence_directory / "producer.json"
    if not producer_path.is_file():
        raise GateFailure(
            f"{result.name}: ran GTest code but did not produce {producer_path} for "
            f"failure-evidence contract {contract.producer}"
        )
    producer_state = _read_producer_state(producer_path)
    if producer_state.get("producer") != contract.producer:
        raise GateFailure(
            f"{result.name}: failure-evidence producer identity "
            f"{producer_state.get('producer')!r} does not match {contract.producer!r}"
        )

    stage = producer_state.get("stage")
    if stage not in {"setup", "capture-started", contract.ready_stage, "completed"}:
        raise GateFailure(f"{result.name}: failure-evidence producer reported invalid stage {stage!r}")
    if stage not in {contract.ready_stage, "completed"}:
        return

    missing: list[str] = []
    empty: list[str] = []
    for relative_path in contract.required_files:
        artifact_path = result.test_evidence_directory.joinpath(*relative_path.parts)
        if not artifact_path.is_file():
            missing.append(relative_path.as_posix())
        elif artifact_path.stat().st_size <= 0:
            empty.append(relative_path.as_posix())
    if missing or empty:
        details: list[str] = []
        if missing:
            details.append("missing=" + ", ".join(missing))
        if empty:
            details.append("empty=" + ", ".join(empty))
        raise GateFailure(
            f"{result.name}: incomplete failure evidence for exact case directory "
            f"{result.test_evidence_directory}: {'; '.join(details)}"
        )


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


def resolve_ctest_executable(cwd: Path, build_directory: Path) -> Path:
    cache_path = cwd / build_directory / "CMakeCache.txt"
    try:
        cache_text = cache_path.read_text(encoding="utf-8")
    except OSError as exc:
        raise GateFailure(f"Failed to read configured CTest identity from {cache_path}: {exc}") from exc

    match = re.search(r"^CMAKE_CTEST_COMMAND(?::[^=]+)?=(.+)$", cache_text, re.MULTILINE)
    if match is None:
        raise GateFailure(f"{cache_path}: CMAKE_CTEST_COMMAND is missing")

    ctest_executable = Path(match.group(1).strip().strip('"'))
    if not ctest_executable.is_absolute():
        ctest_executable = (cache_path.parent / ctest_executable).resolve()
    if not ctest_executable.is_file():
        raise GateFailure(
            f"{cache_path}: configured CTest executable does not exist: {ctest_executable}"
        )
    return ctest_executable


def discover_ctest_tests(
    ctest_executable: Path,
    preset: str,
    cwd: Path,
) -> list[DiscoveredTest]:
    result = _run(
        [str(ctest_executable), "--show-only=json-v1", "--preset", preset],
        cwd=cwd,
    )
    if result.returncode != 0:
        raise GateFailure(result.stdout)
    try:
        data = json.loads(result.stdout)
    except json.JSONDecodeError as exc:
        raise GateFailure(f"Failed to parse ctest show-only JSON: {exc}") from exc
    return parse_ctest_show_only(data)


def create_invocation(
    *,
    artifact_directory: Path,
    preset: str,
    strict_no_skips: bool,
    targets: list[TargetSpec],
) -> InvocationContext:
    started_at_utc = _utc_now()
    timestamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    invocation_id = f"{timestamp}-{uuid.uuid4().hex[:8]}"
    directory = artifact_directory / "invocations" / invocation_id
    directory.mkdir(parents=True, exist_ok=False)
    metadata_path = directory / "invocation.json"
    _write_json(
        metadata_path,
        {
            "schemaVersion": 1,
            "invocationId": invocation_id,
            "status": "running",
            "startedAtUtc": started_at_utc,
            "preset": preset,
            "strictNoSkips": strict_no_skips,
            "host": {
                "platform": platform.platform(),
                "python": sys.version,
            },
            "ci": {
                "githubRunId": os.environ.get("GITHUB_RUN_ID"),
                "githubRunAttempt": os.environ.get("GITHUB_RUN_ATTEMPT"),
                "githubSha": os.environ.get("GITHUB_SHA"),
            },
            "targets": [target.name for target in targets],
        },
    )
    return InvocationContext(
        invocation_id=invocation_id,
        directory=directory,
        metadata_path=metadata_path,
        started_at_utc=started_at_utc,
    )


def _update_invocation_status(
    invocation: InvocationContext,
    *,
    status: str,
    case_count: int,
    error: str | None = None,
) -> None:
    payload = json.loads(invocation.metadata_path.read_text(encoding="utf-8"))
    payload["status"] = status
    payload["completedAtUtc"] = _utc_now()
    payload["caseCount"] = case_count
    if error is not None:
        payload["error"] = error
    _write_json(invocation.metadata_path, payload)


def run_test(
    test: DiscoveredTest,
    *,
    target: TargetSpec,
    ctest_executable: Path,
    preset: str,
    invocation: InvocationContext,
    cwd: Path,
) -> TestResult:
    target_directory = invocation.directory / "targets" / _identity_component(target.name)
    gtest_name = _required_gtest_name(test)
    case_directory = target_directory / "cases" / _identity_component(gtest_name)
    case_directory.mkdir(parents=True, exist_ok=False)
    runner_directory = case_directory / "runner"
    test_evidence_directory = case_directory / "test"
    runner_directory.mkdir()
    test_evidence_directory.mkdir()

    stdout_path = runner_directory / "stdout.log"
    xml_path = runner_directory / "gtest.xml"
    metadata_path = runner_directory / "case.json"
    started_at_utc = _utc_now()
    base_metadata = {
        "schemaVersion": 1,
        "invocationId": invocation.invocation_id,
        "target": target.name,
        "ctestCase": test.name,
        "expectedGTestCase": gtest_name,
        "status": "running",
        "startedAtUtc": started_at_utc,
        "runnerStdout": stdout_path.relative_to(case_directory).as_posix(),
        "gtestXml": xml_path.relative_to(case_directory).as_posix(),
        "testEvidenceDirectory": test_evidence_directory.relative_to(case_directory).as_posix(),
    }
    _write_json(metadata_path, base_metadata)

    result = _run(
        [
            str(ctest_executable),
            "--preset",
            preset,
            "--output-on-failure",
            "--no-tests=error",
            "-R",
            f"^{re.escape(test.name)}$",
        ],
        cwd=cwd,
        env={
            "GTEST_OUTPUT": f"xml:{xml_path.resolve()}",
            "DUCT_GPU_GATE_INVOCATION_ID": invocation.invocation_id,
            "DUCT_GPU_GATE_TARGET": target.name,
            "DUCT_GPU_GATE_CTEST_CASE": test.name,
            "DUCT_GPU_GATE_CASE_ARTIFACT_DIR": str(test_evidence_directory.resolve()),
        },
    )
    stdout_path.write_text(result.stdout, encoding="utf-8")
    xml_error = None
    try:
        summary = parse_gtest_xml(xml_path)
    except GateFailure as exc:
        summary = GTestSummary()
        xml_error = str(exc)

    completed_at_utc = _utc_now()
    # Every case receives a newly created, collision-resistant directory. An XML file cannot be
    # inherited from an earlier invocation, so existence here is stronger and more portable than
    # comparing filesystem timestamps (whose resolution varies across host/mount combinations).
    xml_fresh = xml_path.is_file()
    test_result = TestResult(
        name=test.name,
        gtest_name=gtest_name,
        target=target,
        returncode=result.returncode,
        stdout_path=stdout_path,
        xml_path=xml_path,
        case_directory=case_directory,
        test_evidence_directory=test_evidence_directory,
        metadata_path=metadata_path,
        xml_error=xml_error,
        xml_fresh=xml_fresh,
        summary=summary,
    )
    completed_metadata = dict(base_metadata)
    completed_metadata.update(
        {
            "status": "completed",
            "completedAtUtc": completed_at_utc,
            "returnCode": result.returncode,
            "gtestXmlFresh": xml_fresh,
            "gtest": {
                "tests": summary.tests,
                "failures": summary.failures,
                "errors": summary.errors,
                "disabled": summary.disabled,
                "skipped": summary.skipped,
                "caseNames": list(summary.case_names),
                "parseError": xml_error,
            },
        }
    )
    _write_json(metadata_path, completed_metadata)
    return test_result


def enforce_results(results: list[TestResult], *, strict_no_skips: bool) -> None:
    failures: list[str] = []
    for result in results:
        has_xml = result.xml_path.is_file()
        test_failed = (
            result.returncode != 0
            or result.summary.failures > 0
            or result.summary.errors > 0
        )
        if result.returncode != 0:
            failures.append(f"{result.name}: ctest returned {result.returncode}")
        if result.summary.failures or result.summary.errors:
            failures.append(
                f"{result.name}: GTest reported {result.summary.failures} failure(s) and "
                f"{result.summary.errors} error(s)"
            )
        if test_failed:
            try:
                verify_failure_evidence(result)
            except GateFailure as exc:
                failures.append(str(exc))
        if not has_xml:
            failures.append(f"{result.name}: did not produce GTest XML at {result.xml_path}")
        elif result.xml_error is not None:
            failures.append(result.xml_error)
        elif not result.xml_fresh:
            failures.append(f"{result.name}: GTest XML was not fresh for this exact case invocation")
        elif result.summary.tests <= 0:
            failures.append(f"{result.name}: reported zero GTest tests in {result.xml_path}")
        else:
            expected = (result.gtest_name,)
            if result.summary.case_names != expected:
                failures.append(
                    f"{result.name}: GTest XML identity {result.summary.case_names!r} did not match "
                    f"the exact planned case {expected!r}"
                )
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

    ctest_executable = resolve_ctest_executable(cwd, manifest.build_directory)
    discovered_tests = discover_ctest_tests(ctest_executable, preset, cwd)
    test_plan = plan_required_tests(manifest, discovered_tests)
    invocation = create_invocation(
        artifact_directory=artifact_dir,
        preset=preset,
        strict_no_skips=strict_no_skips,
        targets=manifest.required_targets,
    )
    print(f"[gpu-gate] invocation artifacts: {invocation.directory}", flush=True)

    results: list[TestResult] = []
    try:
        for target, tests in test_plan.items():
            for test in tests:
                print(f"[gpu-gate] {test.name}", flush=True)
                results.append(
                    run_test(
                        test,
                        target=target,
                        ctest_executable=ctest_executable,
                        preset=preset,
                        invocation=invocation,
                        cwd=cwd,
                    )
                )
        enforce_results(results, strict_no_skips=strict_no_skips)
    except GateFailure as exc:
        _update_invocation_status(
            invocation,
            status="failed",
            case_count=len(results),
            error=str(exc),
        )
        raise
    _update_invocation_status(invocation, status="passed", case_count=len(results))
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
