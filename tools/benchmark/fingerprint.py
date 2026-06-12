"""fingerprint.py — compatibilityKey derivation and baseline file I/O.

Shared module for compare_results.py and refresh_baseline.py.
No third-party dependencies; stdlib only (json, pathlib).
"""
from __future__ import annotations

import json
import math
from pathlib import Path

# ---------------------------------------------------------------------------
# compatibilityKey — §3.1
# ---------------------------------------------------------------------------

# Fixed field order for the key.  NEVER change this order; doing so renames
# every existing baseline file and invalidates all stored baselines.
_KEY_FIELDS: tuple[str, ...] = ("os", "compiler", "buildConfig", "cpuFamily", "arch", "simd")


def derive_compatibility_key(environment: dict) -> str:
    """Derive the compatibilityKey string from an A1 environment dict.

    Raises KeyError if any required field is absent — that is an A1 bug (§2,
    guardrail 5); A2 does NOT invent fallback values.

    The key format is:
        <os>-<compiler>-<buildConfig>-<cpuFamily>-<arch>-<simd>
    e.g. "windows-msvc-Debug-amd-zen4-x64-AVX2"
    """
    missing = [f for f in _KEY_FIELDS if f not in environment]
    if missing:
        raise KeyError(
            f"A1 environment block is missing required fields: {missing!r}. "
            "This is an A1 contract violation — fix A1, not A2."
        )
    return "-".join(environment[f] for f in _KEY_FIELDS)


# ---------------------------------------------------------------------------
# Baseline file I/O — §4
# ---------------------------------------------------------------------------

BASELINE_SCHEMA_VERSION = 1
RESULT_SCHEMA_VERSION = 1

_RESULT_ENV_FIELDS: tuple[str, ...] = (
    "os",
    "arch",
    "compiler",
    "compilerVersionMacro",
    "buildConfig",
    "simd",
    "cpuFamily",
    "cpuBrand",
)

_RESULT_CASE_NUMBER_FIELDS: tuple[str, ...] = (
    "bestNsPerOp",
    "medianNsPerOp",
    "worstNsPerOp",
    "opsPerSec",
    "checksum",
)

_RESULT_CASE_INT_FIELDS: tuple[str, ...] = ("iterations", "batchCount", "warmupIterations")


def baseline_path(baseline_dir: Path, compatibility_key: str) -> Path:
    """Return the canonical path for a baseline file."""
    return baseline_dir / f"{compatibility_key}.json"


def _is_number(value: object) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def _is_positive_number(value: object) -> bool:
    return _is_number(value) and float(value) > 0.0


def _is_non_negative_number(value: object) -> bool:
    return _is_number(value) and float(value) >= 0.0


def _is_positive_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and value > 0


def validate_results_document(
    data: object,
    source: Path | str,
    *,
    require_top_level_target: bool,
    require_case_target: bool,
) -> dict:
    """Validate an A1 benchmark results document and return it as a dict.

    Raises ValueError with a source-qualified message on schema violations.
    """
    if not isinstance(data, dict):
        raise ValueError(f"{source}: benchmark results must contain a JSON object")
    version = data.get("schemaVersion")
    if version != RESULT_SCHEMA_VERSION or isinstance(version, bool):
        raise ValueError(
            f"{source}: unsupported schemaVersion {version!r} "
            f"(expected {RESULT_SCHEMA_VERSION})"
        )

    if require_top_level_target:
        target = data.get("target")
        if not isinstance(target, str) or not target:
            raise ValueError(f"{source}: missing or invalid 'target' field")

    environment = data.get("environment")
    if not isinstance(environment, dict):
        raise ValueError(f"{source}: missing or invalid 'environment' object")
    for field in _RESULT_ENV_FIELDS:
        value = environment.get(field)
        if not isinstance(value, str):
            raise ValueError(f"{source}: environment.{field} must be a string")
        if field in _KEY_FIELDS and (not value or value == "unknown"):
            raise ValueError(f"{source}: environment.{field} must be a known non-empty value")
        if field == "compilerVersionMacro" and not value:
            raise ValueError(f"{source}: environment.compilerVersionMacro must be non-empty")

    cases = data.get("cases")
    if not isinstance(cases, list) or not cases:
        raise ValueError(f"{source}: missing, invalid, or empty 'cases' list")
    case_keys: set[str] = set()
    for index, case in enumerate(cases):
        if not isinstance(case, dict):
            raise ValueError(f"{source}: cases[{index}] must be an object")
        for field in ("name", "group"):
            value = case.get(field)
            if not isinstance(value, str) or not value:
                raise ValueError(f"{source}: cases[{index}].{field} must be a non-empty string")
        case_key = f"{case['group']}/{case['name']}"
        if case_key in case_keys:
            raise ValueError(
                f"{source}: duplicate benchmark case key {case_key!r}; "
                "baseline comparison requires one measurement per group/name"
            )
        case_keys.add(case_key)
        if require_case_target:
            target = case.get("target")
            if not isinstance(target, str) or not target:
                raise ValueError(f"{source}: cases[{index}].target must be a non-empty string")
        for field in _RESULT_CASE_NUMBER_FIELDS:
            value = case.get(field)
            if field == "checksum":
                valid = _is_number(value)
            elif field == "medianNsPerOp":
                valid = _is_positive_number(value)
            else:
                valid = _is_non_negative_number(value)
            if not valid:
                raise ValueError(f"{source}: cases[{index}].{field} must be a valid number")
        for field in _RESULT_CASE_INT_FIELDS:
            if not _is_positive_int(case.get(field)):
                raise ValueError(f"{source}: cases[{index}].{field} must be a positive integer")

    return data


def load_baseline(baseline_dir: Path, compatibility_key: str) -> dict | None:
    """Load the baseline JSON for *compatibility_key*, or None if absent."""
    path = baseline_path(baseline_dir, compatibility_key)
    if not path.exists():
        return None
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError(f"Baseline file {path} must contain a JSON object.")

    version = data.get("schemaVersion")
    if version != BASELINE_SCHEMA_VERSION:
        raise ValueError(
            f"Baseline file {path} has schemaVersion {version!r} "
            f"but expected {BASELINE_SCHEMA_VERSION}."
        )
    if data.get("compatibilityKey") != compatibility_key:
        raise ValueError(
            f"Baseline file {path} has compatibilityKey "
            f"{data.get('compatibilityKey')!r} but expected {compatibility_key!r}. "
            "File may be corrupted or misnamed."
        )

    cases = data.get("cases")
    if not isinstance(cases, dict) or not cases:
        raise ValueError(f"Baseline file {path} has invalid or missing 'cases' object.")
    for case_key, case in cases.items():
        if not isinstance(case, dict):
            raise ValueError(f"Baseline file {path} case {case_key!r} must be an object.")
        median = case.get("medianNsPerOp")
        if not _is_positive_number(median):
            raise ValueError(
                f"Baseline file {path} case {case_key!r} has invalid 'medianNsPerOp'."
            )

    thresholds = data.get("thresholds")
    if thresholds is not None:
        if not isinstance(thresholds, dict):
            raise ValueError(f"Baseline file {path} has invalid 'thresholds' object.")
        default_threshold = thresholds.get("default")
        if default_threshold is not None and not _is_non_negative_number(default_threshold):
            raise ValueError(f"Baseline file {path} has invalid 'thresholds.default' value.")
        per_case = thresholds.get("perCase")
        if per_case is not None and not isinstance(per_case, dict):
            raise ValueError(f"Baseline file {path} has invalid 'thresholds.perCase' object.")
        if isinstance(per_case, dict):
            for case_key, threshold in per_case.items():
                if not isinstance(case_key, str) or not case_key:
                    raise ValueError(
                        f"Baseline file {path} has invalid thresholds.perCase key {case_key!r}."
                    )
                if not _is_non_negative_number(threshold):
                    raise ValueError(
                        f"Baseline file {path} has invalid threshold for case {case_key!r}."
                    )
    return data


def write_baseline(baseline_dir: Path, baseline: dict) -> None:
    """Write a baseline dict to the canonical path (create dirs as needed)."""
    key = baseline["compatibilityKey"]
    path = baseline_path(baseline_dir, key)
    baseline_dir.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(baseline, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


# ---------------------------------------------------------------------------
# Case-level threshold helpers — §4, §5
# ---------------------------------------------------------------------------

DEFAULT_THRESHOLD_DEBUG = 0.25   # 25% — Debug is noisy
DEFAULT_THRESHOLD_RELEASE = 0.10  # 10% — Release is tight


def get_default_threshold(build_config: str) -> float:
    """Return the default regression threshold for a given buildConfig."""
    if build_config == "Release":
        return DEFAULT_THRESHOLD_RELEASE
    return DEFAULT_THRESHOLD_DEBUG


def get_case_threshold(case_key: str, thresholds: dict) -> float:
    """Return the effective threshold for *case_key*.

    *thresholds* is the baseline 'thresholds' dict with keys 'default' and
    optional 'perCase'.  Per-case override takes priority.
    """
    per_case = thresholds.get("perCase", {})
    if case_key in per_case:
        return float(per_case[case_key])
    return float(thresholds.get("default", DEFAULT_THRESHOLD_DEBUG))
