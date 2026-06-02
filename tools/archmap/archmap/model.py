from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any


Status = str


@dataclass(frozen=True)
class Standard:
    slug: str
    title: str
    severity: str = "blocking"
    applies_to_layers: tuple[int, ...] | None = None
    path: Path | None = None

    def applies_to(self, layer: int) -> bool:
        return self.applies_to_layers is None or layer in self.applies_to_layers


@dataclass
class ModuleNode:
    id: str
    layer: int
    title: str
    status: Status
    doc: str
    file_path: Path
    path: str | None = None
    group: str | None = None
    cmake_targets: list[str] = field(default_factory=list)
    depends_on: list[str] = field(default_factory=list)
    depends_on_planned: list[str] = field(default_factory=list)
    peer_of: list[str] = field(default_factory=list)
    standards: dict[str, str] = field(default_factory=dict)
    raw: dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class Violation:
    rule_id: str
    severity: str
    module_id: str | None
    message: str
    fix_hint: str
    file: Path | None = None


@dataclass
class ArchitectureGraph:
    docs_root: Path
    repo_root: Path
    modules: dict[str, ModuleNode]
    standards: dict[str, Standard]
    schema_violations: list[Violation] = field(default_factory=list)

    def module_list(self) -> list[ModuleNode]:
        return sorted(self.modules.values(), key=lambda node: (node.layer, node.id))

    def edges(self) -> list[dict[str, str]]:
        edges: list[dict[str, str]] = []
        for module in self.module_list():
            for dep in module.depends_on:
                edges.append({"from": module.id, "to": dep, "kind": "depends_on"})
            for dep in module.depends_on_planned:
                edges.append({"from": module.id, "to": dep, "kind": "depends_on_planned"})
            for peer in module.peer_of:
                edges.append({"from": module.id, "to": peer, "kind": "peer_of"})
        return edges
