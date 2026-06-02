from __future__ import annotations

from pathlib import Path
from tempfile import TemporaryDirectory

from .checks import run_checks
from .model import Violation
from .parser import parse_docs


def write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def create_good_fixture(root: Path) -> Path:
    write_text(
        root / "CMakeLists.txt",
        """cmake_minimum_required(VERSION 3.21)
project(archmap_fixture)

add_library(duct_platform INTERFACE)
add_library(duct_core INTERFACE)
add_library(duct_serialization INTERFACE)
add_library(duct_resource INTERFACE)
add_library(duct_scene INTERFACE)

target_link_libraries(duct_core INTERFACE duct_platform)
target_link_libraries(duct_serialization INTERFACE duct_core)
target_link_libraries(duct_resource INTERFACE duct_core duct_serialization)
target_link_libraries(duct_scene INTERFACE duct_core duct_resource)
""",
    )
    _write_standard(root, "stable-guid-identity", "Stable GUID identity", "[3, 4, 5]")
    _write_standard(root, "layer-discipline", "Layer discipline", None)
    _write_module(
        root,
        "platform",
        "platform",
        0,
        "Platform",
        "stable",
        [],
        ["duct_platform"],
        {"layer-discipline": "implements"},
    )
    _write_module(
        root,
        "core",
        "core",
        1,
        "Core",
        "stable",
        ["platform"],
        ["duct_core"],
        {"layer-discipline": "implements"},
    )
    _write_module(
        root,
        "serialization",
        "serialization",
        3,
        "Serialization",
        "v0",
        ["core"],
        ["duct_serialization"],
        {"stable-guid-identity": "n/a", "layer-discipline": "implements"},
    )
    _write_module(
        root,
        "resource",
        "resource",
        4,
        "Resource",
        "v0",
        ["core", "serialization"],
        ["duct_resource"],
        {"stable-guid-identity": "implements", "layer-discipline": "implements"},
    )
    _write_module(
        root,
        "post-processing",
        "post-processing",
        5,
        "Post Processing",
        "planned",
        ["core"],
        [],
        {"stable-guid-identity": "n/a", "layer-discipline": "implements"},
        depends_on_planned=["resource"],
        peer_of=["scene"],
    )
    _write_module(
        root,
        "scene",
        "scene",
        5,
        "Scene",
        "planned",
        ["core", "resource"],
        ["duct_scene"],
        {"stable-guid-identity": "implements", "layer-discipline": "implements"},
        peer_of=["post-processing"],
    )
    return root


def create_bad_fixture(root: Path, name: str) -> Path:
    if name == "cycle":
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "a", "a", 1, "A", "v0", ["b"], [], {"layer-discipline": "implements"})
        _write_module(root, "b", "b", 1, "B", "v0", ["a"], [], {"layer-discipline": "implements"})
    elif name == "reverse-layer":
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "low", "low", 1, "Low", "v0", ["high"], [], {"layer-discipline": "implements"})
        _write_module(root, "high", "high", 3, "High", "v0", [], [], {"layer-discipline": "implements"})
    elif name == "cmake-missing":
        write_text(
            root / "CMakeLists.txt",
            """cmake_minimum_required(VERSION 3.21)
project(archmap_fixture_bad)
add_library(duct_core INTERFACE)
add_library(duct_resource INTERFACE)
target_link_libraries(duct_resource INTERFACE duct_core)
""",
        )
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "core", "core", 1, "Core", "stable", [], ["duct_core"], {"layer-discipline": "implements"})
        _write_module(root, "resource", "resource", 4, "Resource", "v0", [], ["duct_resource"], {"layer-discipline": "implements"})
    elif name == "undeclared-standard":
        _write_standard(root, "stable-guid-identity", "Stable GUID identity", None)
        _write_module(root, "resource", "resource", 4, "Resource", "v0", [], [], {})
    elif name == "defer-no-ticket":
        _write_standard(root, "stable-guid-identity", "Stable GUID identity", None)
        _write_module(root, "resource", "resource", 4, "Resource", "v0", [], [], {"stable-guid-identity": "defers#later"})
    elif name == "dup-id":
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "a", "duplicate", 1, "A", "v0", [], [], {"layer-discipline": "implements"})
        _write_module(root, "b", "duplicate", 2, "B", "v0", [], [], {"layer-discipline": "implements"})
    elif name == "missing-cmake-target":
        write_text(
            root / "CMakeLists.txt",
            """cmake_minimum_required(VERSION 3.21)
project(archmap_fixture_missing_target)
add_library(duct_core INTERFACE)
""",
        )
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "resource", "resource", 4, "Resource", "v0", [], ["duct_resource"], {"layer-discipline": "implements"})
    elif name == "unknown-dep":
        _write_standard(root, "layer-discipline", "Layer discipline", None)
        _write_module(root, "resource", "resource", 4, "Resource", "v0", ["missing"], [], {"layer-discipline": "implements"})
    else:
        raise ValueError(f"unknown bad fixture: {name}")
    return root


def create_warn_fixture(root: Path, name: str) -> Path:
    if name != "peer-cross-layer":
        raise ValueError(f"unknown warn fixture: {name}")
    _write_standard(root, "layer-discipline", "Layer discipline", None)
    _write_module(root, "core", "core", 1, "Core", "stable", [], [], {"layer-discipline": "implements"}, peer_of=["scene"])
    _write_module(root, "scene", "scene", 5, "Scene", "v0", ["core"], [], {"layer-discipline": "implements"})
    return root


def validate_builtin_fixtures() -> list[str]:
    messages: list[str] = []
    with TemporaryDirectory() as temp_dir:
        temp_root = Path(temp_dir)
        good = create_good_fixture(temp_root / "good")
        good_graph = parse_docs(good / "docs", repo_root=good)
        good_errors = [v for v in run_checks(good_graph, cmake_root=good) if v.severity == "error"]
        messages.extend(_format_violation(v) for v in good_errors)

        expected_bad = {
            "cycle": "no-cycle",
            "reverse-layer": "layer-not-reversed",
            "cmake-missing": "cmake-parity-missing",
            "undeclared-standard": "standards-declared",
            "defer-no-ticket": "defer-has-ticket",
            "dup-id": "id-unique",
            "missing-cmake-target": "cmake-target-exists",
            "unknown-dep": "dep-resolves",
        }
        for name, rule_id in expected_bad.items():
            root = create_bad_fixture(temp_root / "bad" / name, name)
            graph = parse_docs(root / "docs", repo_root=root)
            violations = run_checks(graph, cmake_root=root)
            actual = {v.rule_id for v in violations if v.severity == "error"}
            if rule_id not in actual:
                messages.append(f"fixture {name} did not trigger {rule_id}; got {sorted(actual)}")
    return messages


def _write_standard(root: Path, slug: str, title: str, applies_to_layers: str | None) -> None:
    applies = f"applies_to_layers: {applies_to_layers}\n" if applies_to_layers else ""
    write_text(
        root / "docs" / "standards" / f"{slug}.md",
        f"""---
standard: {slug}
title: {title}
severity: blocking
{applies}---

# {title}
""",
    )


def _write_module(
    root: Path,
    file_stem: str,
    module_id: str,
    layer: int,
    title: str,
    status: str,
    depends_on: list[str],
    cmake_targets: list[str],
    standards: dict[str, str],
    *,
    depends_on_planned: list[str] | None = None,
    peer_of: list[str] | None = None,
) -> None:
    optional = ""
    if cmake_targets:
        optional += f"cmake_targets: [{', '.join(cmake_targets)}]\n"
    if depends_on_planned:
        optional += f"depends_on_planned: [{', '.join(depends_on_planned)}]\n"
    if peer_of:
        optional += f"peer_of: [{', '.join(peer_of)}]\n"
    standards_block = (
        "standards: {}\n"
        if not standards
        else "standards:\n" + "".join(f"  {key}: {value}\n" for key, value in standards.items())
    )
    write_text(
        root / "docs" / "architecture" / f"{file_stem}.md",
        f"""---
id: {module_id}
layer: {layer}
title: {title}
status: {status}
{optional}depends_on: [{', '.join(depends_on)}]
{standards_block}---

# {title}
""",
    )


def _format_violation(violation: Violation) -> str:
    return f"{violation.rule_id}: {violation.message}"
