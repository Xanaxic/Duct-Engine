from __future__ import annotations

import re
from pathlib import Path
from typing import Any

from .model import ModuleNode, Standard, Violation

ID_RE = re.compile(r"^[a-z][a-z0-9-]*$")
GROUP_RE = re.compile(r"^[a-z][a-z0-9-]*$")
CMAKE_TARGET_RE = re.compile(r"^[a-z][a-z0-9_]*$")
STANDARD_VALUE_RE = re.compile(r"^(implements|n/a|defers#\S+)$")
TICKET_RE = re.compile(r"^(issue-\d+|https?://\S+)$")
STATUS_VALUES = {"planned", "v0", "v1", "stable"}
MODULE_FIELDS = {
    "id",
    "layer",
    "title",
    "status",
    "path",
    "group",
    "cmake_targets",
    "depends_on",
    "depends_on_planned",
    "peer_of",
    "standards",
}


def _error(file_path: Path, message: str, fix_hint: str) -> Violation:
    return Violation("schema-valid", "error", None, message, fix_hint, file_path)


def _string_list(value: Any, field: str, file_path: Path) -> tuple[list[str], list[Violation]]:
    if value is None:
        return [], []
    if not isinstance(value, list) or any(not isinstance(item, str) for item in value):
        return [], [_error(file_path, f"{field} must be an array of strings", f"Use {field}: [] or string ids")]
    return list(value), []


def validate_module_data(
    data: dict[str, Any],
    *,
    file_path: Path,
    doc: str,
    repo_root: Path,
) -> tuple[ModuleNode | None, list[Violation]]:
    violations: list[Violation] = []
    for field in sorted(set(data) - MODULE_FIELDS):
        violations.append(_error(file_path, f"unknown field '{field}'", "Remove the field or add it to the schema intentionally"))

    required = ["id", "layer", "title", "status", "depends_on", "standards"]
    for field in required:
        if field not in data:
            violations.append(_error(file_path, f"missing required field '{field}'", f"Add '{field}' to front-matter"))

    module_id = data.get("id")
    if not isinstance(module_id, str) or not ID_RE.match(module_id):
        violations.append(_error(file_path, f"id must match {ID_RE.pattern}", "Use a lower-case slug id"))

    layer = data.get("layer")
    if not isinstance(layer, int) or not 0 <= layer <= 12:
        violations.append(_error(file_path, f"layer must be int 0..12, got {layer!r}", "Use an integer layer value"))

    title = data.get("title")
    if not isinstance(title, str) or not title.strip():
        violations.append(_error(file_path, "title must be a non-empty string", "Add a human-readable title"))

    status = data.get("status")
    if status not in STATUS_VALUES:
        violations.append(_error(file_path, f"status {status!r} not in enum", "Use planned, v0, v1, or stable"))

    source_path = data.get("path")
    if source_path is not None:
        if not isinstance(source_path, str) or not source_path.endswith("/"):
            violations.append(_error(file_path, "path must be a repo-relative directory ending in '/'", "Use path: engine/foo/"))
        elif not (repo_root / source_path).is_dir():
            violations.append(_error(file_path, f"path '{source_path}' does not exist", "Fix the path or omit it"))

    group = data.get("group")
    if group is not None and (not isinstance(group, str) or not GROUP_RE.match(group)):
        violations.append(_error(file_path, "group must be a lower-case slug", "Use a slug such as runtime or renderer"))

    cmake_targets, list_errors = _string_list(data.get("cmake_targets", []), "cmake_targets", file_path)
    violations.extend(list_errors)
    for target in cmake_targets:
        if not CMAKE_TARGET_RE.match(target):
            violations.append(_error(file_path, f"cmake target '{target}' invalid", "Use lower-case target names such as duct_resource"))
    if len(cmake_targets) != len(set(cmake_targets)):
        violations.append(_error(file_path, "cmake_targets contains duplicates", "List each CMake target once"))

    depends_on, list_errors = _string_list(data.get("depends_on"), "depends_on", file_path)
    violations.extend(list_errors)
    depends_on_planned, list_errors = _string_list(
        data.get("depends_on_planned", []), "depends_on_planned", file_path
    )
    violations.extend(list_errors)
    peer_of, list_errors = _string_list(data.get("peer_of", []), "peer_of", file_path)
    violations.extend(list_errors)

    if set(depends_on) & set(depends_on_planned):
        overlap = sorted(set(depends_on) & set(depends_on_planned))[0]
        violations.append(_error(file_path, f"'{overlap}' in both depends_on and depends_on_planned", "Keep each edge in one list"))
    if set(depends_on) & set(peer_of):
        overlap = sorted(set(depends_on) & set(peer_of))[0]
        violations.append(_error(file_path, f"'{overlap}' in both depends_on and peer_of", "Use hard dependency or peer relation, not both"))

    standards = data.get("standards")
    if not isinstance(standards, dict):
        violations.append(_error(file_path, "standards must be a mapping", "Declare implements, n/a, or defers#ticket"))
        standards_map: dict[str, str] = {}
    else:
        standards_map = {}
        for key, value in standards.items():
            if not isinstance(key, str) or not ID_RE.match(key):
                violations.append(_error(file_path, f"standard key {key!r} must be a slug", "Use docs/standards/<slug>.md"))
                continue
            if not isinstance(value, str) or not STANDARD_VALUE_RE.match(value):
                violations.append(_error(file_path, f"standard '{key}' value {value!r} invalid", "Use implements, n/a, or defers#issue-N"))
                continue
            standards_map[key] = value

    if violations:
        return None, violations

    assert isinstance(module_id, str)
    assert isinstance(layer, int)
    assert isinstance(title, str)
    assert isinstance(status, str)
    return ModuleNode(
        id=module_id,
        layer=layer,
        title=title,
        status=status,
        doc=doc,
        file_path=file_path,
        path=source_path,
        group=group,
        cmake_targets=cmake_targets,
        depends_on=depends_on,
        depends_on_planned=depends_on_planned,
        peer_of=peer_of,
        standards=standards_map,
        raw=data,
    ), []


def validate_standard_data(data: dict[str, Any], *, file_path: Path) -> tuple[Standard | None, list[Violation]]:
    slug = file_path.stem
    violations: list[Violation] = []
    standard = data.get("standard")
    if standard != slug:
        violations.append(
            Violation("schema-valid", "error", None, f"{file_path}: standard must equal file slug '{slug}'", "Fix standard front-matter", file_path)
        )
    title = data.get("title")
    if not isinstance(title, str) or not title.strip():
        violations.append(Violation("schema-valid", "error", None, f"{file_path}: title must be non-empty", "Add a title", file_path))
    severity = data.get("severity", "blocking")
    if severity not in {"blocking", "recommended"}:
        violations.append(Violation("schema-valid", "error", None, f"{file_path}: severity invalid", "Use blocking or recommended", file_path))
    applies = data.get("applies_to_layers")
    applies_tuple: tuple[int, ...] | None = None
    if applies is not None:
        if not isinstance(applies, list) or any(not isinstance(item, int) or not 0 <= item <= 12 for item in applies):
            violations.append(Violation("schema-valid", "error", None, f"{file_path}: applies_to_layers invalid", "Use integer layers", file_path))
        else:
            applies_tuple = tuple(applies)
    if violations:
        return None, violations
    assert isinstance(title, str)
    return Standard(slug=slug, title=title, severity=severity, applies_to_layers=applies_tuple, path=file_path), []
