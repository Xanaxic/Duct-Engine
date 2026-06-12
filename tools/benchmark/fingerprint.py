"""fingerprint.py — compatibilityKey derivation and baseline file I/O.

Shared module for compare_results.py and refresh_baseline.py.
No third-party dependencies; stdlib only (json, pathlib).
"""
from __future__ import annotations

import json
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


def baseline_path(baseline_dir: Path, compatibility_key: str) -> Path:
    """Return the canonical path for a baseline file."""
    return baseline_dir / f"{compatibility_key}.json"


def load_baseline(baseline_dir: Path, compatibility_key: str) -> dict | None:
    """Load the baseline JSON for *compatibility_key*, or None if absent."""
    path = baseline_path(baseline_dir, compatibility_key)
    if not path.exists():
        return None
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("compatibilityKey") != compatibility_key:
        raise ValueError(
            f"Baseline file {path} has compatibilityKey "
            f"{data.get('compatibilityKey')!r} but expected {compatibility_key!r}. "
            "File may be corrupted or misnamed."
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
