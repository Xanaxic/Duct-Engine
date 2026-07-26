"""refresh_baseline.py — explicit human-driven baseline refresh.

Usage:
    # Dry-run (preview what would be written, no file changes):
    python tools/benchmark/refresh_baseline.py \\
        --results build/release-msvc-ninja/benchmark-results.json \\
        --baseline-dir docs/reference/benchmark/baselines

    # Actual write (requires --confirm):
    python tools/benchmark/refresh_baseline.py \\
        --results build/release-msvc-ninja/benchmark-results.json \\
        --baseline-dir docs/reference/benchmark/baselines \\
        --confirm

    # Cross-machine override (use with caution):
    python tools/benchmark/refresh_baseline.py \\
        --results build/release-msvc-ninja/benchmark-results.json \\
        --baseline-dir docs/reference/benchmark/baselines \\
        --confirm --force

ANTI-SHORTCUT (§2, guardrail 4):
  - --confirm is REQUIRED to write files; without it only dry-run output is produced.
  - Cross-machine refresh (cpuBrandString mismatch) is refused unless --force is given.
  - This script is NEVER auto-called by the gate; refresh is always a manual human action.
"""
from __future__ import annotations

import argparse
import json
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Iterable

sys.path.insert(0, str(Path(__file__).parent))
from fingerprint import (
    baseline_path,
    derive_compatibility_key,
    get_default_threshold,
    load_baseline,
    write_baseline,
    BASELINE_SCHEMA_VERSION,
    validate_results_document,
)

# ---------------------------------------------------------------------------
# Git helpers (best-effort; failure → omit from metadata, never abort)
# ---------------------------------------------------------------------------


def _git_commit(repo_root: Path) -> str | None:
    import subprocess
    try:
        result = subprocess.run(
            ["git", "-C", str(repo_root), "rev-parse", "--short", "HEAD"],
            capture_output=True, text=True, timeout=5,
        )
        if result.returncode == 0:
            return result.stdout.strip()
    except Exception:
        pass
    return None


def _git_dirty(repo_root: Path, ignored_paths: Iterable[Path] = ()) -> bool | None:
    import subprocess
    ignored: set[str] = set()
    repo_root_resolved = repo_root.resolve()
    for path in ignored_paths:
        try:
            ignored.add(path.resolve().relative_to(repo_root_resolved).as_posix())
        except ValueError:
            continue

    try:
        result = subprocess.run(
            ["git", "-C", str(repo_root), "status", "--porcelain", "--untracked-files=no"],
            capture_output=True, text=True, timeout=5,
        )
        if result.returncode == 0:
            for line in result.stdout.splitlines():
                if len(line) <= 3:
                    return True
                path_text = line[3:]
                if " -> " in path_text:
                    path_text = path_text.rsplit(" -> ", maxsplit=1)[-1]
                if path_text.replace("\\", "/") not in ignored:
                    return True
            return False
    except Exception:
        pass
    return None


# ---------------------------------------------------------------------------
# Core refresh logic
# ---------------------------------------------------------------------------


def build_baseline_from_results(
    results: dict,
    thresholds: dict | None = None,
    preserved_metadata: dict | None = None,
) -> dict:
    """Construct a baseline dict from an A1 aggregated results dict."""
    environment = results["environment"]
    compat_key = derive_compatibility_key(environment)
    cases_out: dict[str, dict] = {}

    for case in results.get("cases", []):
        case_key = f"{case['group']}/{case['name']}"
        cases_out[case_key] = {
            "medianNsPerOp": case["medianNsPerOp"],
            "sampleCount": case["batchCount"],
            "warmupCount": case["warmupIterations"],
        }

    # Default thresholds based on buildConfig
    build_config = environment.get("buildConfig", "Debug")
    default_threshold = get_default_threshold(build_config)
    if thresholds is None:
        thresholds = {"default": default_threshold}

    metadata = {
        "cpuBrandString": environment.get("cpuBrand", ""),
    }
    if preserved_metadata is not None:
        compiler_full_version = preserved_metadata.get("compilerFullVersion")
        if isinstance(compiler_full_version, str) and compiler_full_version:
            metadata["compilerFullVersion"] = compiler_full_version
    metadata["generatedAtUtc"] = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    baseline = {
        "schemaVersion": BASELINE_SCHEMA_VERSION,
        "compatibilityKey": compat_key,
        "metadata": metadata,
        "cases": cases_out,
        "thresholds": thresholds,
    }
    return baseline


def run(
    *,
    results_path: Path,
    baseline_dir: Path,
    confirm: bool,
    force: bool,
    repo_root: Path | None = None,
) -> int:
    """Execute the refresh; return exit code (0=ok, 1=error/refused)."""

    # Load measured results
    try:
        results = json.loads(results_path.read_text(encoding="utf-8"))
        results = validate_results_document(
            results,
            results_path,
            require_top_level_target=False,
            require_case_target=True,
        )
    except Exception as exc:
        print(f"error: failed to read or validate results file {results_path}: {exc}", file=sys.stderr)
        return 1

    environment = results["environment"]

    # Derive key
    try:
        compat_key = derive_compatibility_key(environment)
    except KeyError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    new_cpu_brand = environment.get("cpuBrand", "")

    # Cross-machine guard: if an existing baseline exists for this key but was
    # generated on a different machine, refuse unless --force.
    try:
        existing = load_baseline(baseline_dir, compat_key)
    except Exception as exc:
        print(
            f"error: failed to load existing baseline for key '{compat_key}': {exc}",
            file=sys.stderr,
        )
        return 1
    if existing is not None and not force:
        existing_cpu = existing.get("metadata", {}).get("cpuBrandString", "")
        if existing_cpu and existing_cpu != new_cpu_brand:
            print(
                f"❌ REFRESH REFUSED: existing baseline was generated on a different machine.\n"
                f"   Baseline cpu:  {existing_cpu!r}\n"
                f"   Current cpu:   {new_cpu_brand!r}\n"
                f"   compatibilityKey: {compat_key}\n"
                "   This may indicate you are on the wrong machine. "
                "   Use --force to override (and understand what you are doing).",
                file=sys.stderr,
            )
            return 1

    dest = baseline_path(baseline_dir, compat_key)

    # Enrich metadata with git info if available.
    _repo_root = repo_root or Path(__file__).parent.parent.parent
    commit = _git_commit(_repo_root)
    dirty = _git_dirty(_repo_root, ignored_paths=(dest,))

    existing_thresholds = None
    if existing is not None:
        existing_thresholds = existing.get("thresholds")
        if existing_thresholds is not None and not isinstance(existing_thresholds, dict):
            print(
                f"error: existing baseline for key '{compat_key}' has invalid 'thresholds'.",
                file=sys.stderr,
            )
            return 1

    # Build the new baseline. Refresh updates measurements and metadata; an
    # existing gate threshold policy is preserved unless no policy exists yet.
    existing_metadata = existing.get("metadata", {}) if existing is not None else {}
    new_baseline = build_baseline_from_results(
        results,
        thresholds=existing_thresholds,
        preserved_metadata=existing_metadata,
    )
    if commit is not None:
        new_baseline["metadata"]["commit"] = commit
    if dirty is not None:
        new_baseline["metadata"]["dirty"] = dirty

    if not confirm:
        # Dry-run: show what would be written
        print(f"[DRY-RUN] Would write baseline to: {dest}")
        print(f"  compatibilityKey: {compat_key}")
        print(f"  cases:            {len(new_baseline['cases'])}")
        print(f"  cpuBrandString:   {new_cpu_brand!r}")
        if commit:
            print(f"  commit:           {commit}")
        print(
            "\nRe-run with --confirm to actually write the file. "
            "No files were changed."
        )
        return 0

    # Confirmed — write
    if force and existing is not None:
        existing_cpu = existing.get("metadata", {}).get("cpuBrandString", "")
        if existing_cpu and existing_cpu != new_cpu_brand:
            print(
                f"⚠️  WARNING: --force override applied. Overwriting baseline from "
                f"machine {existing_cpu!r} with data from {new_cpu_brand!r}."
            )

    write_baseline(baseline_dir, new_baseline)
    print(
        f"✅ Baseline written: {dest}\n"
        f"   compatibilityKey: {compat_key}\n"
        f"   cases: {len(new_baseline['cases'])}\n"
        f"   cpuBrandString: {new_cpu_brand!r}"
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Explicit baseline refresh — must be run manually on the baseline machine.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )
    parser.add_argument(
        "--results",
        required=True,
        type=Path,
        help="Path to A1 aggregated benchmark-results.json.",
    )
    parser.add_argument(
        "--baseline-dir",
        required=True,
        type=Path,
        help="Directory where <compatibilityKey>.json baselines live.",
    )
    parser.add_argument(
        "--confirm",
        action="store_true",
        default=False,
        help="Actually write the baseline file. Without this flag, only a dry-run is performed.",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        default=False,
        help=(
            "Override cross-machine cpuBrandString mismatch guard. "
            "Use only when intentionally refreshing from a different machine."
        ),
    )

    args = parser.parse_args(argv)

    if not args.results.exists():
        print(f"error: results file does not exist: {args.results}", file=sys.stderr)
        return 1
    if not args.baseline_dir.exists() and not args.confirm:
        # For dry-run, baseline dir may not exist yet — that's fine
        pass
    elif not args.baseline_dir.exists() and args.confirm:
        # Will be created by write_baseline, but let's warn
        print(f"note: baseline-dir {args.baseline_dir} does not exist; it will be created.")

    return run(
        results_path=args.results,
        baseline_dir=args.baseline_dir,
        confirm=args.confirm,
        force=args.force,
    )


if __name__ == "__main__":
    raise SystemExit(main())
