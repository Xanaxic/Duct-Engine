from __future__ import annotations

from pathlib import Path

from .cmake_introspect import parse_declared_targets, parse_target_links
from .model import ArchitectureGraph, ModuleNode, Violation
from .schema import TICKET_RE


def run_checks(
    graph: ArchitectureGraph,
    *,
    cmake_root: Path | None = None,
    strict_cmake_parity: bool = False,
) -> list[Violation]:
    violations = list(graph.schema_violations)
    violations.extend(_check_dep_resolves(graph))
    violations.extend(_check_cycles(graph))
    violations.extend(_check_layers(graph))
    violations.extend(_check_standards(graph))
    violations.extend(_check_cmake_parity(graph, cmake_root or graph.repo_root, strict_cmake_parity))
    violations.extend(_check_peer_symmetry(graph))
    violations.extend(_check_orphans(graph))
    return violations


def _violation(rule_id: str, severity: str, module: ModuleNode | None, message: str, fix_hint: str) -> Violation:
    return Violation(rule_id, severity, module.id if module else None, message, fix_hint, module.file_path if module else None)


def _check_dep_resolves(graph: ArchitectureGraph) -> list[Violation]:
    violations: list[Violation] = []
    ids = set(graph.modules)
    for module in graph.module_list():
        for field in ("depends_on", "depends_on_planned", "peer_of"):
            for dep in getattr(module, field):
                if dep not in ids:
                    violations.append(_violation("dep-resolves", "error", module, f"{module.id} {field} '{dep}' (unknown)", "Check spelling or add the module doc"))
    return violations


def _check_cycles(graph: ArchitectureGraph) -> list[Violation]:
    visited: set[str] = set()
    active: set[str] = set()
    stack: list[str] = []
    violations: list[Violation] = []

    def visit(module_id: str) -> None:
        if module_id in active:
            cycle = stack[stack.index(module_id) :] + [module_id]
            violations.append(Violation("no-cycle", "error", module_id, "cycle: " + " -> ".join(cycle), "Break the cycle or introduce a lower-level interface"))
            return
        if module_id in visited:
            return
        visited.add(module_id)
        active.add(module_id)
        stack.append(module_id)
        module = graph.modules[module_id]
        for dep in module.depends_on:
            if dep in graph.modules:
                visit(dep)
        stack.pop()
        active.remove(module_id)

    for module_id in sorted(graph.modules):
        visit(module_id)
    return violations


def _check_layers(graph: ArchitectureGraph) -> list[Violation]:
    violations: list[Violation] = []
    for module in graph.module_list():
        for dep_id in module.depends_on:
            dep = graph.modules.get(dep_id)
            if dep and dep.layer > module.layer:
                violations.append(_violation("layer-not-reversed", "error", module, f"{module.id}(L{module.layer}) depends_on {dep.id}(L{dep.layer}): reverse dependency", "Move dependency downward or invert via interface"))
        for peer_id in module.peer_of:
            peer = graph.modules.get(peer_id)
            if peer and peer.layer != module.layer:
                violations.append(_violation("peer-same-layer", "warn", module, f"peer_of across layers: {module.id}(L{module.layer}) <-> {peer.id}(L{peer.layer})", "Confirm whether this should be depends_on, or accept cross-layer collaboration"))
    return violations


def _check_standards(graph: ArchitectureGraph) -> list[Violation]:
    violations: list[Violation] = []
    for module in graph.module_list():
        for key, value in module.standards.items():
            if key not in graph.standards:
                violations.append(_violation("standard-exists", "error", module, f"unknown standard '{key}'", "Create docs/standards/<key>.md or fix the key"))
            if value.startswith("defers#"):
                ticket = value.split("#", 1)[1]
                if not TICKET_RE.match(ticket):
                    violations.append(_violation("defer-has-ticket", "error", module, f"{module.id} defers '{key}' without a valid ticket", "Use defers#issue-N or a URL"))
        for standard in graph.standards.values():
            if standard.applies_to(module.layer) and standard.slug not in module.standards:
                violations.append(_violation("standards-declared", "error", module, f"{module.id}: standard '{standard.slug}' not declared", "Add implements, n/a, or defers#ticket"))
    return violations


def _check_cmake_parity(graph: ArchitectureGraph, cmake_root: Path, strict: bool) -> list[Violation]:
    violations: list[Violation] = []
    target_to_id: dict[str, str] = {}
    for module in graph.module_list():
        for target in module.cmake_targets:
            owner = target_to_id.get(target)
            if owner:
                violations.append(
                    _violation(
                        "cmake-target-unique",
                        "error",
                        module,
                        f"cmake target '{target}' is declared by both {owner} and {module.id}",
                        "Assign each CMake target to exactly one module",
                    )
                )
            else:
                target_to_id[target] = module.id

    declared_targets = parse_declared_targets(cmake_root)
    target_links = parse_target_links(cmake_root, set(target_to_id))
    for module in graph.module_list():
        if not module.cmake_targets:
            continue
        missing_targets = [target for target in module.cmake_targets if declared_targets and target not in declared_targets]
        for target in missing_targets:
            violations.append(
                _violation(
                    "cmake-target-exists",
                    "error",
                    module,
                    f"{module.id} declares cmake target '{target}' but CMake does not define it",
                    "Fix cmake_targets or add the missing CMake target",
                )
            )
        if missing_targets:
            continue
        cmake_deps: set[str] = set()
        for target in module.cmake_targets:
            for dep_target in target_links.get(target, set()):
                dep_id = target_to_id.get(dep_target)
                if dep_id and dep_id != module.id:
                    cmake_deps.add(dep_id)
        declared = set(module.depends_on)
        planned = set(module.depends_on_planned)
        for dep in sorted(cmake_deps - declared - planned):
            violations.append(_violation("cmake-parity-missing", "error", module, f"{module.id}: CMake links '{dep}' but front-matter omits it", "Add it to depends_on"))
        for dep in sorted(declared - cmake_deps):
            severity = "error" if strict else "warn"
            violations.append(_violation("cmake-parity-extra", severity, module, f"{module.id} declares '{dep}' not linked in CMake", "Move to depends_on_planned or add CMake linkage"))
    return violations


def _check_peer_symmetry(graph: ArchitectureGraph) -> list[Violation]:
    violations: list[Violation] = []
    for module in graph.module_list():
        for peer_id in module.peer_of:
            peer = graph.modules.get(peer_id)
            if peer and module.id not in peer.peer_of:
                violations.append(_violation("peer-symmetry", "warn", module, f"{module.id} peers {peer_id} but not vice versa", "Add reciprocal peer_of if the relation is symmetric"))
    return violations


def _check_orphans(graph: ArchitectureGraph) -> list[Violation]:
    inbound: dict[str, int] = {module_id: 0 for module_id in graph.modules}
    outbound: dict[str, int] = {module_id: 0 for module_id in graph.modules}
    for module in graph.module_list():
        outbound[module.id] += len(module.depends_on) + len(module.depends_on_planned) + len(module.peer_of)
        for dep in module.depends_on + module.depends_on_planned + module.peer_of:
            if dep in inbound:
                inbound[dep] += 1
    return [
        _violation("orphan-module", "warn", graph.modules[module_id], f"{module_id}: no edges", "Confirm this is an entry/root module or add dependencies")
        for module_id in sorted(graph.modules)
        if inbound[module_id] == 0 and outbound[module_id] == 0
    ]
