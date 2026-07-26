#!/usr/bin/env python3
"""Validate the approved Project Manager exact-RGBA baseline corpus."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import sys
from datetime import datetime
from pathlib import Path
from typing import Any


SHA256_PATTERN = re.compile(r"^[0-9a-f]{64}$")
REVISION_PATTERN = re.compile(r"^[0-9a-f]{40}$")
UTC_TIMESTAMP_FORMAT = "%Y-%m-%dT%H:%M:%SZ"
DEFAULT_THEME_ASSETS = [
    "engine/ui/ui_theme/ui_theme_tokens.h",
    "engine/ui/ui_theme/ui_theme.cpp",
]
DEFAULT_FONT_ASSETS = [
    "resources/engine/ui/fonts/Inter-Regular.ttf",
    "resources/engine/ui/fonts/Inter-Medium.ttf",
    "resources/engine/ui/fonts/Inter-SemiBold.ttf",
    "resources/engine/ui/fonts/JetBrainsMono-Regular.ttf",
]
DEFAULT_ICON_ASSETS = ["resources/engine/ui/icons/duct_editor_icons.png"]


class BaselineValidationError(RuntimeError):
    pass


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _text_sha256(path: Path) -> str:
    """Hash text with a checkout-independent newline representation."""
    try:
        contents = path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as error:
        raise BaselineValidationError(f"cannot read UTF-8 text: {path}: {error}") from error
    return hashlib.sha256(contents.encode("utf-8")).hexdigest()


def _load_object(path: Path, label: str) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise BaselineValidationError(f"cannot read {label}: {path}: {error}") from error
    if not isinstance(value, dict):
        raise BaselineValidationError(f"{label} root must be an object: {path}")
    return value


def _require_object(value: Any, label: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise BaselineValidationError(f"{label} must be an object")
    return value


def _require_list(value: Any, label: str) -> list[Any]:
    if not isinstance(value, list):
        raise BaselineValidationError(f"{label} must be an array")
    return value


def _require_string(value: Any, label: str) -> str:
    if not isinstance(value, str) or not value:
        raise BaselineValidationError(f"{label} must be a non-empty string")
    return value


def _require_integer(value: Any, label: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise BaselineValidationError(f"{label} must be an integer")
    return value


def _resolve_inside(root: Path, relative: str, label: str) -> Path:
    path = Path(relative)
    if path.is_absolute():
        raise BaselineValidationError(f"{label} must be repository-relative: {relative}")
    resolved = (root / path).resolve()
    try:
        resolved.relative_to(root)
    except ValueError as error:
        raise BaselineValidationError(f"{label} escapes repository root: {relative}") from error
    return resolved


def _case_key(
    scenario: str, dpi_percent: int, window_state: str, interaction: str
) -> tuple[str, int, str, str]:
    return scenario, dpi_percent, window_state, interaction


def _case_file_name(case: tuple[str, int, str, str]) -> str:
    scenario, dpi_percent, window_state, interaction = case
    return f"{scenario}-dpi{dpi_percent}-{window_state}-{interaction}-client.png"


def _expected_cases(matrix: dict[str, Any]) -> set[tuple[str, int, str, str]]:
    if _require_integer(matrix.get("version"), "matrix.version") != 4:
        raise BaselineValidationError("Project Manager visual matrix version 4 is required")

    dpi_percents = [
        _require_integer(value, "matrix.dpiPercents[]")
        for value in _require_list(matrix.get("dpiPercents"), "matrix.dpiPercents")
    ]
    window_states = [
        _require_string(value, "matrix.windowStates[]")
        for value in _require_list(matrix.get("windowStates"), "matrix.windowStates")
    ]
    scenarios = [
        _require_string(value, "matrix.scenarios[]")
        for value in _require_list(matrix.get("scenarios"), "matrix.scenarios")
    ]
    interactions: list[tuple[str, str, list[int], list[str]]] = []
    for case_index, raw_case in enumerate(
        _require_list(matrix.get("interactionCases"), "matrix.interactionCases")
    ):
        interaction_case = _require_object(
            raw_case, f"matrix.interactionCases[{case_index}]"
        )
        scenario = _require_string(
            interaction_case.get("scenario"),
            f"matrix.interactionCases[{case_index}].scenario",
        )
        for state_index, raw_state in enumerate(
            _require_list(
                interaction_case.get("states"),
                f"matrix.interactionCases[{case_index}].states",
            )
        ):
            state = _require_object(
                raw_state,
                f"matrix.interactionCases[{case_index}].states[{state_index}]",
            )
            interaction = _require_string(
                state.get("id"),
                f"matrix.interactionCases[{case_index}].states[{state_index}].id",
            )
            raw_interaction_dpi_percents = state.get("dpiPercents")
            if raw_interaction_dpi_percents is None:
                interaction_dpi_percents = dpi_percents
            else:
                interaction_dpi_percents = [
                    _require_integer(
                        value,
                        (
                            f"matrix.interactionCases[{case_index}].states[{state_index}]"
                            ".dpiPercents[]"
                        ),
                    )
                    for value in _require_list(
                        raw_interaction_dpi_percents,
                        (
                            f"matrix.interactionCases[{case_index}].states[{state_index}]"
                            ".dpiPercents"
                        ),
                    )
                ]
                if not interaction_dpi_percents:
                    raise BaselineValidationError(
                        "interaction dpiPercents must not be empty"
                    )
                unknown_dpi_percents = set(interaction_dpi_percents) - set(dpi_percents)
                if unknown_dpi_percents:
                    raise BaselineValidationError(
                        "interaction dpiPercents contain unknown value: "
                        + ", ".join(str(value) for value in sorted(unknown_dpi_percents))
                    )
            raw_interaction_window_states = state.get("windowStates")
            if raw_interaction_window_states is None:
                interaction_window_states = window_states
            else:
                interaction_window_states = [
                    _require_string(
                        value,
                        (
                            f"matrix.interactionCases[{case_index}].states[{state_index}]"
                            ".windowStates[]"
                        ),
                    )
                    for value in _require_list(
                        raw_interaction_window_states,
                        (
                            f"matrix.interactionCases[{case_index}].states[{state_index}]"
                            ".windowStates"
                        ),
                    )
                ]
                if not interaction_window_states:
                    raise BaselineValidationError(
                        "interaction windowStates must not be empty"
                    )
                unknown_window_states = set(interaction_window_states) - set(window_states)
                if unknown_window_states:
                    raise BaselineValidationError(
                        "interaction windowStates contain unknown state: "
                        + ", ".join(sorted(unknown_window_states))
                    )
            interactions.append(
                (scenario, interaction, interaction_dpi_percents, interaction_window_states)
            )

    expected: set[tuple[str, int, str, str]] = set()
    for dpi_percent in dpi_percents:
        for window_state in window_states:
            for scenario in scenarios:
                case = _case_key(scenario, dpi_percent, window_state, "none")
                if case in expected:
                    raise BaselineValidationError(f"duplicate matrix case: {_case_file_name(case)}")
                expected.add(case)
            for (
                scenario,
                interaction,
                interaction_dpi_percents,
                interaction_window_states,
            ) in interactions:
                if dpi_percent not in interaction_dpi_percents:
                    continue
                if window_state not in interaction_window_states:
                    continue
                case = _case_key(scenario, dpi_percent, window_state, interaction)
                if case in expected:
                    raise BaselineValidationError(f"duplicate matrix case: {_case_file_name(case)}")
                expected.add(case)
    if not expected:
        raise BaselineValidationError("matrix must define at least one visual case")
    return expected


def _validate_environment_assets(
    repo_root: Path,
    environment: dict[str, Any],
    group_name: str,
    *,
    text_assets: bool = False,
) -> list[dict[str, str]]:
    assets = _require_list(environment.get(group_name), f"environment.{group_name}")
    if not assets:
        raise BaselineValidationError(f"environment.{group_name} must not be empty")
    seen_paths: set[str] = set()
    records: list[dict[str, str]] = []
    for index, raw_asset in enumerate(assets):
        asset = _require_object(raw_asset, f"environment.{group_name}[{index}]")
        relative = _require_string(
            asset.get("path"), f"environment.{group_name}[{index}].path"
        )
        expected_hash = _require_string(
            asset.get("sha256"), f"environment.{group_name}[{index}].sha256"
        )
        if not SHA256_PATTERN.fullmatch(expected_hash):
            raise BaselineValidationError(
                f"environment.{group_name}[{index}].sha256 must be lowercase SHA256"
            )
        if relative in seen_paths:
            raise BaselineValidationError(f"duplicate environment asset path: {relative}")
        seen_paths.add(relative)
        path = _resolve_inside(repo_root, relative, "environment asset path")
        if not path.is_file():
            raise BaselineValidationError(f"missing environment asset: {relative}")
        actual_hash = _text_sha256(path) if text_assets else _sha256(path)
        if actual_hash != expected_hash:
            raise BaselineValidationError(
                "environment asset SHA256 mismatch: "
                f"{relative}: expected={expected_hash}, actual={actual_hash}"
            )
        records.append({"path": relative, "sha256": expected_hash})
    return records


def _build_asset_records(
    repo_root: Path, relative_paths: list[str], *, text_assets: bool = False
) -> list[dict[str, str]]:
    records: list[dict[str, str]] = []
    seen: set[str] = set()
    for relative in relative_paths:
        if relative in seen:
            raise BaselineValidationError(f"duplicate candidate environment asset: {relative}")
        seen.add(relative)
        path = _resolve_inside(repo_root, relative, "candidate environment asset")
        if not path.is_file():
            raise BaselineValidationError(f"missing candidate environment asset: {relative}")
        asset_hash = _text_sha256(path) if text_assets else _sha256(path)
        records.append({"path": relative, "sha256": asset_hash})
    if not records:
        raise BaselineValidationError("candidate environment asset group must not be empty")
    return records


def _asset_group_fingerprint(records: list[dict[str, str]]) -> str:
    digest = hashlib.sha256()
    for record in records:
        digest.update(record["path"].encode("utf-8"))
        digest.update(b"\0")
        digest.update(record["sha256"].encode("ascii"))
        digest.update(b"\n")
    return digest.hexdigest()


def prepare_candidate(
    *,
    repo_root: Path,
    matrix_path: Path,
    capture_root: Path,
    output_root: Path,
    source_revision: str,
    os_name: str,
    os_build: str,
    renderer_backend: str,
    renderer_adapter: str,
    theme_assets: list[str],
    font_assets: list[str],
    icon_assets: list[str],
) -> int:
    repo_root = repo_root.resolve()
    matrix_path = matrix_path.resolve()
    capture_root = capture_root.resolve()
    output_root = output_root.resolve()
    build_root = (repo_root / "build").resolve()
    for path, label in ((capture_root, "capture root"), (output_root, "candidate output")):
        try:
            path.relative_to(build_root)
        except ValueError as error:
            raise BaselineValidationError(f"{label} must stay below build/: {path}") from error
    if not REVISION_PATTERN.fullmatch(source_revision):
        raise BaselineValidationError("candidate source revision must be a lowercase 40-hex commit")
    for value, label in (
        (os_name, "candidate OS name"),
        (os_build, "candidate OS build"),
        (renderer_backend, "candidate renderer backend"),
        (renderer_adapter, "candidate renderer adapter"),
    ):
        _require_string(value, label)
    if not capture_root.is_dir():
        raise BaselineValidationError(f"candidate capture root does not exist: {capture_root}")
    if output_root.exists() and any(output_root.iterdir()):
        raise BaselineValidationError(f"candidate output must be empty: {output_root}")

    matrix = _load_object(matrix_path, "visual matrix")
    expected_cases = _expected_cases(matrix)
    expected_files = {_case_file_name(case) for case in expected_cases}
    actual_files = {
        path.name for path in capture_root.glob("*-client.png") if path.is_file()
    }
    missing_files = expected_files - actual_files
    if missing_files:
        raise BaselineValidationError(
            f"candidate capture missing case: {', '.join(sorted(missing_files))}"
        )
    orphan_files = actual_files - expected_files
    if orphan_files:
        raise BaselineValidationError(
            f"candidate capture has orphan case: {', '.join(sorted(orphan_files))}"
        )

    theme_records = _build_asset_records(repo_root, theme_assets, text_assets=True)
    font_records = _build_asset_records(repo_root, font_assets)
    icon_records = _build_asset_records(repo_root, icon_assets)
    output_root.mkdir(parents=True, exist_ok=True)
    baselines: list[dict[str, Any]] = []
    for case in sorted(expected_cases, key=_case_file_name):
        file_name = _case_file_name(case)
        source = capture_root / file_name
        destination = output_root / file_name
        shutil.copy2(source, destination)
        scenario, dpi_percent, window_state, interaction = case
        baselines.append(
            {
                "scenario": scenario,
                "dpiPercent": dpi_percent,
                "windowState": window_state,
                "interaction": interaction,
                "file": file_name,
                "sha256": _sha256(destination),
            }
        )

    manifest = {
        "version": 1,
        "matrix": {"version": 4, "sha256": _text_sha256(matrix_path)},
        "sourceRevision": source_revision,
        "approval": {"status": "candidate"},
        "environment": {
            "os": {"name": os_name, "build": os_build},
            "renderer": {"backend": renderer_backend, "adapter": renderer_adapter},
            "theme": {
                "id": "PreviewGraphite",
                "version": f"sha256:{_asset_group_fingerprint(theme_records)}",
                "assets": theme_records,
            },
            "fonts": font_records,
            "icons": icon_records,
        },
        "baselines": baselines,
    }
    manifest_path = output_root / "baseline_manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return len(expected_cases)


def validate_baseline_corpus(repo_root: Path, matrix_path: Path, manifest_path: Path) -> int:
    repo_root = repo_root.resolve()
    matrix_path = matrix_path.resolve()
    manifest_path = manifest_path.resolve()
    matrix = _load_object(matrix_path, "visual matrix")
    manifest = _load_object(manifest_path, "baseline manifest")

    baseline_root_relative = _require_string(
        matrix.get("baselineRoot"), "matrix.baselineRoot"
    )
    baseline_root = _resolve_inside(repo_root, baseline_root_relative, "matrix.baselineRoot")
    if baseline_root != manifest_path.parent:
        raise BaselineValidationError(
            "baseline manifest must live directly in matrix.baselineRoot"
        )
    declared_manifest = _require_string(
        matrix.get("baselineManifest"), "matrix.baselineManifest"
    )
    if _resolve_inside(repo_root, declared_manifest, "matrix.baselineManifest") != manifest_path:
        raise BaselineValidationError("matrix.baselineManifest does not match checker input")

    if _require_integer(manifest.get("version"), "manifest.version") != 1:
        raise BaselineValidationError("Project Manager baseline manifest version 1 is required")
    matrix_record = _require_object(manifest.get("matrix"), "manifest.matrix")
    if _require_integer(matrix_record.get("version"), "manifest.matrix.version") != 4:
        raise BaselineValidationError("manifest.matrix.version must be 4")
    declared_matrix_hash = _require_string(
        matrix_record.get("sha256"), "manifest.matrix.sha256"
    )
    actual_matrix_hash = _text_sha256(matrix_path)
    if declared_matrix_hash != actual_matrix_hash:
        raise BaselineValidationError(
            "matrix SHA256 mismatch: "
            f"expected={declared_matrix_hash}, actual={actual_matrix_hash}"
        )

    source_revision = _require_string(
        manifest.get("sourceRevision"), "manifest.sourceRevision"
    )
    if not REVISION_PATTERN.fullmatch(source_revision):
        raise BaselineValidationError("manifest.sourceRevision must be a lowercase 40-hex commit")

    approval = _require_object(manifest.get("approval"), "manifest.approval")
    if approval.get("status") != "approved":
        raise BaselineValidationError("approval status must be 'approved'")
    approved_at_utc = _require_string(
        approval.get("approvedAtUtc"), "manifest.approval.approvedAtUtc"
    )
    try:
        datetime.strptime(approved_at_utc, UTC_TIMESTAMP_FORMAT)
    except ValueError as error:
        raise BaselineValidationError(
            "manifest.approval.approvedAtUtc must use UTC YYYY-MM-DDTHH:MM:SSZ"
        ) from error
    _require_string(approval.get("record"), "manifest.approval.record")

    environment = _require_object(manifest.get("environment"), "manifest.environment")
    os_record = _require_object(environment.get("os"), "environment.os")
    _require_string(os_record.get("name"), "environment.os.name")
    _require_string(os_record.get("build"), "environment.os.build")
    renderer = _require_object(environment.get("renderer"), "environment.renderer")
    _require_string(renderer.get("backend"), "environment.renderer.backend")
    _require_string(renderer.get("adapter"), "environment.renderer.adapter")
    theme = _require_object(environment.get("theme"), "environment.theme")
    _require_string(theme.get("id"), "environment.theme.id")
    theme_version = _require_string(theme.get("version"), "environment.theme.version")
    if not theme_version.startswith("sha256:") or not SHA256_PATTERN.fullmatch(
        theme_version.removeprefix("sha256:")
    ):
        raise BaselineValidationError("environment.theme.version must be a sha256 fingerprint")
    theme_assets = _validate_environment_assets(
        repo_root, theme, "assets", text_assets=True
    )
    expected_theme_version = f"sha256:{_asset_group_fingerprint(theme_assets)}"
    if theme_version != expected_theme_version:
        raise BaselineValidationError(
            "environment theme fingerprint mismatch: "
            f"expected={expected_theme_version}, actual={theme_version}"
        )
    _validate_environment_assets(repo_root, environment, "fonts")
    _validate_environment_assets(repo_root, environment, "icons")

    expected_cases = _expected_cases(matrix)
    raw_baselines = _require_list(manifest.get("baselines"), "manifest.baselines")
    declared_cases: set[tuple[str, int, str, str]] = set()
    declared_files: set[str] = set()
    for index, raw_baseline in enumerate(raw_baselines):
        baseline = _require_object(raw_baseline, f"manifest.baselines[{index}]")
        scenario = _require_string(
            baseline.get("scenario"), f"manifest.baselines[{index}].scenario"
        )
        dpi_percent = _require_integer(
            baseline.get("dpiPercent"), f"manifest.baselines[{index}].dpiPercent"
        )
        window_state = _require_string(
            baseline.get("windowState"), f"manifest.baselines[{index}].windowState"
        )
        interaction = _require_string(
            baseline.get("interaction"), f"manifest.baselines[{index}].interaction"
        )
        file_name = _require_string(
            baseline.get("file"), f"manifest.baselines[{index}].file"
        )
        expected_hash = _require_string(
            baseline.get("sha256"), f"manifest.baselines[{index}].sha256"
        )
        if Path(file_name).name != file_name or Path(file_name).is_absolute():
            raise BaselineValidationError(
                f"baseline file must be a plain file name: {file_name}"
            )
        case = _case_key(scenario, dpi_percent, window_state, interaction)
        if case in declared_cases:
            raise BaselineValidationError(f"duplicate baseline case: {_case_file_name(case)}")
        declared_cases.add(case)
        if file_name in declared_files:
            raise BaselineValidationError(f"duplicate baseline file: {file_name}")
        declared_files.add(file_name)
        canonical_name = _case_file_name(case)
        if file_name != canonical_name:
            raise BaselineValidationError(
                f"baseline file name does not match case: expected={canonical_name}, actual={file_name}"
            )
        if not SHA256_PATTERN.fullmatch(expected_hash):
            raise BaselineValidationError(
                f"manifest.baselines[{index}].sha256 must be lowercase SHA256"
            )
        baseline_path = baseline_root / file_name
        if not baseline_path.is_file():
            raise BaselineValidationError(f"missing baseline file: {file_name}")
        actual_hash = _sha256(baseline_path)
        if actual_hash != expected_hash:
            raise BaselineValidationError(
                "baseline SHA256 mismatch: "
                f"{file_name}: expected={expected_hash}, actual={actual_hash}"
            )

    missing_cases = expected_cases - declared_cases
    if missing_cases:
        names = ", ".join(sorted(_case_file_name(case) for case in missing_cases))
        raise BaselineValidationError(f"missing baseline case: {names}")
    unexpected_cases = declared_cases - expected_cases
    if unexpected_cases:
        names = ", ".join(sorted(_case_file_name(case) for case in unexpected_cases))
        raise BaselineValidationError(f"unexpected baseline case: {names}")

    actual_files = {path.name for path in baseline_root.glob("*.png") if path.is_file()}
    orphan_files = actual_files - declared_files
    if orphan_files:
        raise BaselineValidationError(
            f"orphan baseline file: {', '.join(sorted(orphan_files))}"
        )
    return len(expected_cases)


def _parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    check = subparsers.add_parser("check", help="validate an approved baseline corpus")
    check.add_argument("--repo-root", type=Path, required=True)
    check.add_argument("--matrix", type=Path, required=True)
    check.add_argument("--manifest", type=Path, required=True)
    candidate = subparsers.add_parser(
        "prepare-candidate",
        help="copy a complete capture corpus below build/ and write an unapproved manifest",
    )
    candidate.add_argument("--repo-root", type=Path, required=True)
    candidate.add_argument("--matrix", type=Path, required=True)
    candidate.add_argument("--capture-root", type=Path, required=True)
    candidate.add_argument("--output-root", type=Path, required=True)
    candidate.add_argument("--source-revision", required=True)
    candidate.add_argument("--os-name", required=True)
    candidate.add_argument("--os-build", required=True)
    candidate.add_argument("--renderer-backend", required=True)
    candidate.add_argument("--renderer-adapter", required=True)
    candidate.add_argument("--theme-asset", action="append")
    candidate.add_argument("--font-asset", action="append")
    candidate.add_argument("--icon-asset", action="append")
    return parser.parse_args()


def main() -> int:
    args = _parse_args()
    try:
        if args.command == "check":
            count = validate_baseline_corpus(args.repo_root, args.matrix, args.manifest)
            print(f"{count} approved Project Manager visual baselines verified.")
            return 0
        if args.command == "prepare-candidate":
            count = prepare_candidate(
                repo_root=args.repo_root,
                matrix_path=args.matrix,
                capture_root=args.capture_root,
                output_root=args.output_root,
                source_revision=args.source_revision,
                os_name=args.os_name,
                os_build=args.os_build,
                renderer_backend=args.renderer_backend,
                renderer_adapter=args.renderer_adapter,
                theme_assets=args.theme_asset or DEFAULT_THEME_ASSETS,
                font_assets=args.font_asset or DEFAULT_FONT_ASSETS,
                icon_assets=args.icon_asset or DEFAULT_ICON_ASSETS,
            )
            print(
                f"{count} Project Manager visual baseline candidates prepared below build/. "
                "Approval status remains candidate."
            )
            return 0
    except BaselineValidationError as error:
        print(f"Project Manager baseline validation failed: {error}", file=sys.stderr)
        return 1
    raise AssertionError(f"unhandled command: {args.command}")


if __name__ == "__main__":
    raise SystemExit(main())
