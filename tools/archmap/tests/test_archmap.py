from __future__ import annotations

import subprocess
from pathlib import Path

from archmap.cli import main
from archmap.checks import run_checks
from archmap.cmake_introspect import parse_target_links
from archmap.fixture_validation import create_bad_fixture, create_good_fixture, create_warn_fixture
from archmap.generate import render_architecture_json, render_map, render_module_registry, write_outputs
from archmap.parser import parse_docs


def error_rule_ids(root: Path) -> set[str]:
    graph = parse_docs(root / "docs", repo_root=root)
    return {violation.rule_id for violation in run_checks(graph, cmake_root=root) if violation.severity == "error"}


def test_good_fixture_generates_outputs(tmp_path: Path) -> None:
    root = create_good_fixture(tmp_path / "good")
    graph = parse_docs(root / "docs", repo_root=root)
    errors = [violation for violation in run_checks(graph, cmake_root=root) if violation.severity == "error"]

    assert errors == []
    assert "flowchart TB" in render_map(graph)
    assert '"schema_version": 1' in render_architecture_json(graph)
    assert '"cmake_targets"' in render_architecture_json(graph)
    assert "Initialization Order" in render_module_registry(graph)


def test_bad_fixtures_trigger_expected_rules(tmp_path: Path) -> None:
    expected = {
        "cycle": "no-cycle",
        "reverse-layer": "layer-not-reversed",
        "cmake-missing": "cmake-parity-missing",
        "undeclared-standard": "standards-declared",
        "defer-no-ticket": "defer-has-ticket",
        "dup-id": "id-unique",
        "missing-cmake-target": "cmake-target-exists",
        "unknown-dep": "dep-resolves",
    }
    for name, rule_id in expected.items():
        root = create_bad_fixture(tmp_path / "bad" / name, name)
        assert rule_id in error_rule_ids(root)


def test_warn_fixture_exits_without_errors(tmp_path: Path) -> None:
    root = create_warn_fixture(tmp_path / "warn" / "peer-cross-layer", "peer-cross-layer")
    graph = parse_docs(root / "docs", repo_root=root)
    violations = run_checks(graph, cmake_root=root)

    assert "peer-same-layer" in {violation.rule_id for violation in violations}
    assert [violation for violation in violations if violation.severity == "error"] == []


def test_generated_markdown_outputs_are_not_reparsed(tmp_path: Path) -> None:
    root = tmp_path / "repo"
    create_good_fixture(root)
    graph = parse_docs(root / "docs", repo_root=root)

    write_outputs(graph)

    reparsed = parse_docs(root / "docs", repo_root=root)
    errors = [violation for violation in run_checks(reparsed, cmake_root=root) if violation.severity == "error"]
    assert errors == []


def test_non_module_architecture_docs_are_not_reparsed(tmp_path: Path) -> None:
    root = tmp_path / "repo"
    create_good_fixture(root)
    architecture = root / "docs" / "architecture"
    (architecture / "00-overview.md").write_text("# Overview\n", encoding="utf-8")
    (architecture / "AGENTS.md").write_text("# Instructions\n", encoding="utf-8")
    (architecture / "ARCHITECTURE_GAP_AUDIT.md").write_text("# Audit\n", encoding="utf-8")
    (architecture / "IMPLEMENTATION_STATUS.md").write_text("# Status\n", encoding="utf-8")
    (architecture / "05-infrastructure").mkdir(exist_ok=True)
    (architecture / "05-infrastructure" / "module-registry.md").write_text("# Registry\n", encoding="utf-8")

    graph = parse_docs(root / "docs", repo_root=root)
    errors = [violation for violation in run_checks(graph, cmake_root=root) if violation.severity == "error"]

    assert errors == []


def test_cmake_introspection_ignores_pytest_managed_fixtures(tmp_path: Path) -> None:
    root = tmp_path / "repo"
    root.mkdir()
    (root / "CMakeLists.txt").write_text(
        "target_link_libraries(duct_platform PRIVATE duct_core)\n",
        encoding="utf-8",
    )
    pytest_fixture = root / ".pytest-managed" / "fixture"
    pytest_fixture.mkdir(parents=True)
    (pytest_fixture / "CMakeLists.txt").write_text(
        "target_link_libraries(duct_platform PRIVATE duct_application)\n",
        encoding="utf-8",
    )

    links = parse_target_links(root, {"duct_platform", "duct_core", "duct_application"})

    assert links == {"duct_platform": {"duct_core"}}


def test_generated_check_does_not_write_when_docs_are_invalid(tmp_path: Path) -> None:
    root = tmp_path / "repo"
    create_bad_fixture(root, "undeclared-standard")

    result = main(["--docs", str(root / "docs"), "--repo-root", str(root), "check", "--generated"])

    assert result == 1
    assert not (root / "docs" / "architecture" / "MAP.md").exists()
    assert not (root / "docs" / "architecture" / "architecture.json").exists()
    assert not (root / "docs" / "architecture" / "05-infrastructure" / "module-registry.md").exists()


def test_generated_check_rejects_untracked_outputs(tmp_path: Path) -> None:
    root = tmp_path / "repo"
    create_good_fixture(root)
    subprocess.run(["git", "init"], cwd=root, check=True, capture_output=True, text=True)
    graph = parse_docs(root / "docs", repo_root=root)
    write_outputs(graph)

    result = main(["--docs", str(root / "docs"), "--repo-root", str(root), "check", "--generated"])

    assert result == 1


def test_check_rejects_missing_docs_root(tmp_path: Path) -> None:
    result = main(["--docs", str(tmp_path / "absent"), "--repo-root", str(tmp_path), "check"])

    assert result == 2


def test_check_rejects_empty_docs_scan_unless_allowed(tmp_path: Path) -> None:
    docs = tmp_path / "docs"
    docs.mkdir()

    assert main(["--docs", str(docs), "--repo-root", str(tmp_path), "check"]) == 1
    assert (
        main(["--docs", str(docs), "--repo-root", str(tmp_path), "check", "--allow-empty"]) == 0
    )


def test_crlf_front_matter_is_supported(tmp_path: Path) -> None:
    docs = tmp_path / "docs"
    (docs / "architecture").mkdir(parents=True)
    (docs / "standards").mkdir(parents=True)
    (docs / "standards" / "layer-discipline.md").write_text(
        "---\r\nstandard: layer-discipline\r\ntitle: Layer Discipline\r\nseverity: blocking\r\n---\r\n# Standard\r\n",
        encoding="utf-8",
    )
    (docs / "architecture" / "core.md").write_text(
        "---\r\nid: core\r\nlayer: 1\r\ntitle: Core\r\nstatus: stable\r\ndepends_on: []\r\nstandards:\r\n  layer-discipline: implements\r\n---\r\n# Core\r\n",
        encoding="utf-8",
    )

    graph = parse_docs(docs, repo_root=tmp_path)
    assert graph.modules["core"].id == "core"
    assert [violation for violation in run_checks(graph, cmake_root=tmp_path) if violation.severity == "error"] == []


def test_legacy_cmake_target_field_is_rejected(tmp_path: Path) -> None:
    docs = tmp_path / "docs"
    (docs / "architecture").mkdir(parents=True)
    (docs / "standards").mkdir(parents=True)
    (docs / "standards" / "layer-discipline.md").write_text(
        "---\nstandard: layer-discipline\ntitle: Layer Discipline\nseverity: blocking\n---\n# Standard\n",
        encoding="utf-8",
    )
    (docs / "architecture" / "core.md").write_text(
        "---\nid: core\nlayer: 1\ntitle: Core\nstatus: stable\ncmake_target: duct_core\ndepends_on: []\nstandards:\n  layer-discipline: implements\n---\n# Core\n",
        encoding="utf-8",
    )

    graph = parse_docs(docs, repo_root=tmp_path)

    assert "core" not in graph.modules
    assert any("unknown field 'cmake_target'" in violation.message for violation in graph.schema_violations)


def test_cmake_introspection_prunes_excluded_directories_before_descent(tmp_path, monkeypatch):
    import os
    from archmap.cmake_introspect import _iter_cmake_files

    root = tmp_path / "repo"
    excluded = root / "build" / "nested"
    included = root / "engine"
    excluded.mkdir(parents=True)
    included.mkdir()
    (excluded / "CMakeLists.txt").write_text("", encoding="utf-8")
    (included / "CMakeLists.txt").write_text("", encoding="utf-8")
    scanned = []
    scandir = os.scandir

    def observe(path):
        scanned.append(Path(path))
        return scandir(path)

    monkeypatch.setattr(os, "scandir", observe)
    assert list(_iter_cmake_files(root)) == [included / "CMakeLists.txt"]
    assert root / "build" not in scanned
    assert excluded not in scanned
