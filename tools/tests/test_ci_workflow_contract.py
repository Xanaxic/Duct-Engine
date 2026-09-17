"""Contract tests for hosted CI reproducibility and cache finalization."""

from __future__ import annotations

import json
import re
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
GITHUB_ROOT = REPO_ROOT / ".github"
EXTERNAL_ACTION_REF = re.compile(r"uses:\s+([^./\s][^@\s]*)@([^\s#]+)")
FULL_COMMIT_SHA = re.compile(r"[0-9a-f]{40}")


def _read(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def _workflow_triggers(workflow: str) -> list[str]:
    lines = workflow.splitlines()
    on_index = lines.index("on:")
    triggers: list[str] = []
    for line in lines[on_index + 1 :]:
        if line and not line[0].isspace():
            break
        match = re.fullmatch(r"  ([a-zA-Z_]+):", line)
        if match is not None:
            triggers.append(match.group(1))
    return triggers


def test_all_workflows_are_manual_only() -> None:
    workflow_paths = sorted((GITHUB_ROOT / "workflows").glob("*.yml"))

    assert workflow_paths
    for path in workflow_paths:
        workflow = path.read_text(encoding="utf-8")
        assert _workflow_triggers(workflow) == ["workflow_dispatch"], path


def test_external_actions_are_pinned_to_full_commit_shas() -> None:
    action_files = sorted(GITHUB_ROOT.rglob("*.yml"))
    refs: list[tuple[Path, str, str]] = []
    for path in action_files:
        for owner_action, revision in EXTERNAL_ACTION_REF.findall(path.read_text(encoding="utf-8")):
            refs.append((path, owner_action, revision))

    assert refs
    unpinned = [
        f"{path.relative_to(REPO_ROOT)}: {owner_action}@{revision}"
        for path, owner_action, revision in refs
        if FULL_COMMIT_SHA.fullmatch(revision) is None
    ]
    assert unpinned == []


def test_hosted_linux_workflows_pin_the_runner_image() -> None:
    ci_workflows = (
        _read(".github/workflows/ci.yml"),
        _read(".github/workflows/ci-deep.yml"),
    )

    assert all("runs-on: ubuntu-latest" not in workflow for workflow in ci_workflows)
    assert sum(workflow.count("runs-on: ubuntu-24.04") for workflow in ci_workflows) == 8


def test_each_linux_build_setup_has_retry_and_cache_finalization() -> None:
    for path in (
        ".github/workflows/ci.yml",
        ".github/workflows/ci-deep.yml",
    ):
        workflow = _read(path)
        setup_count = workflow.count("uses: ./.github/actions/setup-linux-build")

        assert setup_count > 0
        assert workflow.count("tools/ci/run_cmake_configure_with_retry.py") == setup_count
        assert workflow.count("uses: ./.github/actions/save-linux-build-cache") == setup_count
        assert (
            workflow.count("if: always() && steps.linux-build-cache.outcome == 'success'")
            == setup_count
        )


def test_linux_cache_actions_separate_restore_from_save() -> None:
    setup_action = _read(".github/actions/setup-linux-build/action.yml")
    save_action = _read(".github/actions/save-linux-build-cache/action.yml")

    assert setup_action.count("actions/cache/restore@") == 3
    assert "actions/cache/save@" not in setup_action
    assert save_action.count("actions/cache/save@") == 3
    assert "actions/cache/restore@" not in save_action


def test_vcpkg_manifest_pins_a_full_builtin_baseline() -> None:
    manifest = json.loads(_read("vcpkg.json"))
    pinned_toolchain = _read("cmake/vcpkg-version.txt").strip()

    assert FULL_COMMIT_SHA.fullmatch(manifest["builtin-baseline"]) is not None
    assert manifest["builtin-baseline"] == pinned_toolchain


def test_linux_setup_selects_the_repo_pinned_vcpkg_toolchain() -> None:
    setup_action = _read(".github/actions/setup-linux-build/action.yml")

    assert "cmake/vcpkg-version.txt" in setup_action
    assert 'git -C "$VCPKG_ROOT" checkout --detach "$pinned_commit"' in setup_action
    assert '"$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics' in setup_action


def test_ci_preflight_installs_and_checks_the_pinned_clang_format() -> None:
    workflow = _read(".github/workflows/ci.yml")
    pin = _read("tools/clang-format-version.txt").strip()

    assert pin == "22.1.4"
    assert "tools/clang-format-version.txt" in workflow
    assert "python tools/check_clang_format.py --root . --version-only" in workflow
    assert "clang-format==$(tr -d '[:space:]' < tools/clang-format-version.txt)" in workflow


def test_hosted_label_filtered_ctest_fails_on_empty_selection() -> None:
    for path in (
        ".github/workflows/ci.yml",
        ".github/workflows/ci-deep.yml",
    ):
        workflow = _read(path)
        ctest_lines = [
            line.strip() for line in workflow.splitlines() if "ctest " in line and " -L " in line
        ]

        assert ctest_lines, path
        assert all("--no-tests=error" in line for line in ctest_lines), path


def test_ci_classify_runs_an_explicit_full_audit() -> None:
    workflow = _read(".github/workflows/ci.yml")

    assert (
        "python tools/ci/classify_changed_paths.py \\\n"
        "            --full \\\n"
        "            --format github"
    ) in workflow
    assert "--path" not in workflow
    assert "Classify full repository audit" in workflow
