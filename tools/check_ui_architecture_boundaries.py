#!/usr/bin/env python3
"""UI architecture guard for the editor/product/lab split.

This checker protects the editor UI ownership contract:
  - product code must not depend on labs
  - Project Manager surface drawing lives in editor_surfaces
  - native Dear ImGui remains private to DGUI/backend implementation seams
  - shared surfaces must not own product controller or platform workflow logic

Usage:
    python tools/check_ui_architecture_boundaries.py [--root DIR]
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable


SKIP_DIR_NAMES = {
    ".git",
    "build",
    "Testing",
    "extern",
}

SOURCE_SUFFIXES = {
    ".c",
    ".cc",
    ".cpp",
    ".h",
    ".hpp",
    ".inl",
    ".md",
    ".txt",
}

NATIVE_SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp", ".inl"}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+([<"][^>"]+[>"])')
NATIVE_UI_PATTERNS = (
    (re.compile(r'^\s*#\s*include\s*[<"](?:imgui(?:_internal)?|ImGuizmo)\.h'),
     "production UI code must not include Dear ImGui or ImGuizmo headers"),
    (re.compile(r'\bImGui::'), "production UI code must not call Dear ImGui directly"),
    (re.compile(r'\b(?:ImGuiContext|ImGuiIO|ImGuiID|ImDrawList|ImDrawData|ImTextureID|ImFont|ImVec[234]|ImGuiDockNode|ImGuiWindowClass)\b'),
     "production UI code must not expose Dear ImGui native types"),
    (re.compile(r'\bImGuizmo(?:::|\b)'), "production UI code must not depend on ImGuizmo directly"),
)

NATIVE_UI_ALLOWED_PREFIXES = (
    "engine/ui/dgui/",
    "engine/ui/imgui_backend/",
    "tests/unit/dgui/",
    "tests/unit/imgui_backend/",
    # These tests deliberately drive real ImGui input to verify public DGUI
    # widgets/panels; production code remains forbidden from doing so.
    "tests/unit/editor_widgets/",
    "tests/unit/editor_panels/",
)

NATIVE_UI_ALLOWED_PATHS = {
    "labs/multi_window_lab/multi_window_lab_render_path.cpp",
    "labs/multi_window_lab/scripted_detach_redock.cpp",
    "labs/native_chrome_lab/native_chrome_lab_render_path.cpp",
    "tests/integration/rendering/test_imgui_backend_gpu.cpp",
}

NATIVE_UI_PRODUCTION_PREFIXES = (
    "engine/",
    "editor-app/",
    "runtime-app/",
    "labs/",
)

NATIVE_UI_TEST_PREFIXES = ("tests/",)

DGUI_NATIVE_STYLE_OWNER = "engine/ui/dgui/internal/dgui_native_style.cpp"
DGUI_NATIVE_INTERACTION_OWNER = "engine/ui/dgui/internal/dgui_native_interaction.cpp"
DGUI_NATIVE_STYLE_PATTERN = re.compile(
    r"\bImGui::(?:PushStyleColor|PopStyleColor|PushStyleVar|PopStyleVar)\s*\("
)
DGUI_NATIVE_INTERACTION_PATTERN = re.compile(
    r"\bImGui::(?:InvisibleButton|IsItemHovered|IsItemActive|IsItemFocused|"
    r"IsItemActivated|IsItemEdited|GetItemID|IsMouseDoubleClicked)\s*\("
)
DGUI_NATIVE_HEADER_PATTERN = re.compile(
    r'^\s*#\s*include\s*[<"](?:imgui(?:_internal)?|ImGuizmo)\.h'
)

UI_DRAW_CONTEXT_PUBLIC_PREFIXES = (
    "engine/ui/editor_widgets/",
    "engine/ui/editor_surfaces/",
)

ALLOWED_IMGUI_CMAKE_PATHS = {
    "editor-app/app/CMakeLists.txt",
    "engine/ui/dgui/CMakeLists.txt",
    "engine/ui/imgui_backend/CMakeLists.txt",
    "tests/unit/dgui/CMakeLists.txt",
    "tests/unit/imgui_backend/CMakeLists.txt",
}
PROJECT_MANAGER_SURFACE_INTERNAL_HEADERS = {
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h",
    "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h",
    "engine/ui/editor_surfaces/project_manager_surface_internal.h",
}

DGUI_INTERNAL_INCLUDE_RE = re.compile(
    r'^\s*#\s*include\s+[<"]engine/ui/dgui/internal/[^>"]+[>"]'
)

DGUI_INTERNAL_ALLOWED_PREFIXES = (
    "engine/ui/dgui/",
    "tests/unit/dgui/",
)

BACKEND_FRAME_API_PATTERNS = (
    (
        re.compile(
            r'\b(?:backend_?|imgui[A-Za-z0-9_]*|[A-Za-z0-9_]*imgui[A-Za-z0-9_]*)'
            r'\s*(?:->|\.)\s*BeginFrame\s*\('
        ),
        "BeginFrame",
    ),
    (
        re.compile(
            r'\b(?:backend_?|imgui[A-Za-z0-9_]*|[A-Za-z0-9_]*imgui[A-Za-z0-9_]*)'
            r'\s*(?:->|\.)\s*EndFrame\s*\('
        ),
        "EndFrame",
    ),
    (
        re.compile(
            r'\b(?:backend_?|imgui[A-Za-z0-9_]*|[A-Za-z0-9_]*imgui[A-Za-z0-9_]*)'
            r'\s*(?:->|\.)\s*AbortFrame\s*\('
        ),
        "AbortFrame",
    ),
)

BACKEND_FRAME_API_ALLOWED_PATHS = {
    "editor-app/app/render/editor_ui_frame_session.cpp",
}

BACKEND_FRAME_API_SCAN_PREFIXES = (
    "engine/ui/editor_framework/",
    "engine/ui/editor_panels/",
    "engine/ui/editor_surfaces/",
    "engine/ui/editor_tools/",
    "engine/ui/editor_widgets/",
    "editor-app/",
)

LOW_LEVEL_DGUI_HELPER_PATTERNS = (
    (
        re.compile(r"\bdgui::SameLine\s*\("),
        "upper UI layers must use semantic DGUI layout APIs instead of SameLine helper",
    ),
    (
        re.compile(r"\bdgui::TextUnformatted\s*\("),
        "upper UI layers must use semantic DGUI text APIs instead of TextUnformatted helper",
    ),
)

LOW_LEVEL_DGUI_HELPER_SCAN_PREFIXES = (
    "engine/ui/editor_framework/",
    "engine/ui/editor_panels/",
    "engine/ui/editor_surfaces/",
    "engine/ui/editor_tools/",
    "engine/ui/editor_widgets/",
    "editor-app/",
)

DGUI_CANVAS_PUBLIC_CONTRACT_PATH = "engine/ui/dgui/dgui_canvas.h"
DGUI_CANVAS_FORBIDDEN_PUBLIC_PATTERNS = (
    (
        re.compile(
            r"\b(?:DguiCanvasStyle|DguiCanvasPopup|DguiCanvasChild|DguiCanvasTextInput|"
            r"DguiCanvasSelect|DguiCanvasKey|BeginStyleScope|BeginPopupScope|"
            r"BeginModalPopupScope|BeginChildScope|TextInput|SelectOption|OpenPopup|"
            r"CloseCurrentPopup|IsPopupOpen|KeyPressed|SetCursorScreenPosition|"
            r"SetNextItemWidth|SetNextWindowPosition|SetNextWindowSize|Spacing|Dummy)\b"
        ),
        "DguiCanvas public API must remain geometry/draw-only; controls/layout belong in dgui_controls",
    ),
)


@dataclass(frozen=True)
class Violation:
    file: str
    line: int
    text: str
    description: str


@dataclass(frozen=True)
class FilePatternRule:
    rel_path: str
    patterns: tuple[tuple[str, str], ...]


@dataclass(frozen=True)
class DirectoryPatternRule:
    rel_prefix: str
    patterns: tuple[tuple[str, str], ...]


PROJECT_MANAGER_SURFACE_PATTERNS = (
    ("DuctPanelHeader(", "Project Manager surface shell must live in shared surface"),
    ("DuctTextButton(", "Project Manager action buttons must live in shared surface"),
    ("DuctFeedbackBanner(", "Project Manager feedback banners must live in shared surface"),
    ("DuctEmptyState(", "Project Manager empty state must live in shared surface"),
    ("DuctProjectRow(", "Project Manager rows must live in shared surface"),
    ("SearchBox(", "Project Manager search UI must live in shared surface"),
    ("BeginPopupModal", "Project Manager modal UI must live in shared surface"),
    ("##manager_", "Project Manager modal IDs must live in shared surface"),
    ("##modal_", "Project Manager modal IDs must live in shared surface"),
)

PROJECT_MANAGER_SURFACE_FORBIDDEN_PRODUCT_PATTERNS = (
    (
        "ProjectManagerController",
        "shared Project Manager renderer must not depend on product controller logic",
    ),
    (
        "BeginOpenFileDialog",
        "shared Project Manager renderer must not start platform file dialogs",
    ),
    (
        "BeginSelectFolderDialog",
        "shared Project Manager renderer must not start platform folder dialogs",
    ),
    ("RequestQuit", "shared Project Manager renderer must not control application lifetime"),
)


DIRECTORY_PATTERN_RULES = (
    DirectoryPatternRule(
        "editor-app/app/manager/",
        PROJECT_MANAGER_SURFACE_PATTERNS,
    ),
    DirectoryPatternRule(
        "engine/ui/editor_surfaces/project_manager_surface",
        PROJECT_MANAGER_SURFACE_FORBIDDEN_PRODUCT_PATTERNS,
    ),
)

PROJECT_MANAGER_SURFACE_PATTERN_EXCEPTIONS: dict[str, set[str]] = {}

FILE_PATTERN_RULES = (
    FilePatternRule(
        "editor-app/app/manager/project_manager_render_path.cpp",
        (
            (
                "DrawProjectManagerSurface(",
                "Project Manager render path must delegate through the app-private surface route",
            ),
        ),
    ),
)

ALLOWED_PROJECT_MANAGER_SURFACE_PATHS = {
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h",
    "engine/ui/editor_surfaces/project_manager_surface_actions_internal.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_controls.h",
    "engine/ui/editor_surfaces/project_manager_surface_controls.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_intent.h",
    "engine/ui/editor_surfaces/project_manager_surface_layout.h",
    "engine/ui/editor_surfaces/project_manager_surface_layout.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_model.h",
    "engine/ui/editor_surfaces/project_manager_surface_model.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_runtime.h",
    "engine/ui/editor_surfaces/project_manager_surface_runtime.cpp",
    "engine/ui/editor_surfaces/project_manager_surface_style.h",
    "engine/ui/editor_surfaces/project_manager_surface_style.cpp",
    "engine/ui/editor_surfaces/project_manager_surface.h",
    "engine/ui/editor_surfaces/project_manager_surface.cpp",
    "editor-app/app/manager/project_manager_surface_route.h",
    "editor-app/app/manager/project_manager_surface_route.cpp",
}

PROJECT_MANAGER_SURFACE_RENDERER_TOKENS = (
    "DrawProjectManagerSurface",
    "ProjectManagerChrome",
    "ResolveProjectManagerSurface",
)
PROJECT_MANAGER_SURFACE_ALLOWED_PATHS = {
    "editor-app/app/manager/project_manager_surface_route.h",
    "editor-app/app/manager/project_manager_surface_route.cpp",
}
PROJECT_MANAGER_SURFACE_ALLOWED_PREFIXES = (
    "engine/ui/editor_surfaces/project_manager_surface_",
    "engine/ui/editor_surfaces/project_manager_surface.",
)
PROJECT_MANAGER_SURFACE_IMPLEMENTATION_PREFIX = (
    "engine/ui/editor_surfaces/project_manager_surface"
)
PROJECT_MANAGER_SURFACE_PUBLIC_IMPLEMENTATION_PATH = (
    "engine/ui/editor_surfaces/project_manager_surface.cpp"
)
PROJECT_MANAGER_SURFACE_DEFINITION_RE = re.compile(
    r"\bauto\s+DrawProjectManagerSurface\s*\([^;{]*\)[^;{]*\{", re.DOTALL
)
APP_OWNED_PM_MOCK_TOKENS = (
    "ProjectManagerMockDataSource",
    "ProjectManagerPreviewScenario",
    "ProjectManagerMockContentView",
    "ProjectManagerMockCatalog",
    "ProjectManagerMockIntentHandler",
    "project_manager/mock",
    "project_manager/preview",
)
R9_LEGACY_SYMBOL_RULES = {
    "engine/ui/editor_panels/inspector_panel.h": ("Draw(editor_framework::EditContext",),
    "engine/ui/editor_panels/inspector_panel.cpp": ("InspectorPanel::Draw(editor_framework::EditContext",),
    "engine/ui/editor_panels/hierarchy_panel.h": ("Draw(editor_framework::EditContext",),
    "engine/ui/editor_panels/hierarchy_panel.cpp": ("HierarchyPanel::Draw(editor_framework::EditContext",),
    "engine/ui/editor_framework/viewport_panel.h": ("Draw(ui_runtime::UiTextureHandle", "MouseInside("),
    "engine/ui/editor_framework/viewport_panel.cpp": ("ViewportPanel::Draw(ui_runtime::UiTextureHandle",),
}
RENDER_PATH_IMPLEMENTATION_PATHS = {
    "editor-app/app/render/editor_render_path.cpp",
    "editor-app/app/render/editor_render_path.h",
    "editor-app/app/manager/project_manager_render_path.cpp",
    "editor-app/app/manager/project_manager_render_path.h",
}
NATIVE_FONT_ATLAS_ALLOWED_PREFIXES = (
    "engine/ui/dgui/",
    "engine/ui/imgui_backend/",
)
NATIVE_FONT_ATLAS_TOKENS = ("ImFontAtlas", "Fonts->", "GetTexDataAs")

UI_SCALE_QUERY_OWNER = "editor-app/app/render/editor_product_ui_host.cpp"
UI_SCALE_QUERY_SCAN_PREFIXES = (
    "editor-app/app/render/",
    "editor-app/app/product/",
    "editor-app/app/workbench/",
    "editor-app/app/manager/",
)
PRODUCT_FONT_RESOLUTION_SCAN_PREFIXES = (
    "editor-app/app/product/",
    "editor-app/app/workbench/",
    "editor-app/app/manager/",
    "engine/ui/editor_panels/",
    "engine/ui/editor_surfaces/",
    "engine/ui/editor_widgets/",
)
PRODUCT_FONT_RESOLUTION_TOKENS = ("IUiFontResolver", "ResolveFont(", "fontResolver")
UPPER_UI_FRAMEBUFFER_SCALE_SCAN_PREFIXES = (
    "editor-app/app/product/",
    "editor-app/app/manager/",
    "editor-app/app/workbench/",
    "engine/ui/editor_panels/",
    "engine/ui/editor_surfaces/",
    "engine/ui/editor_widgets/",
)
OBSOLETE_EDITOR_PREVIEW_PREFIX = "editor-app/app/preview/"
OBSOLETE_EDITOR_PREVIEW_TOKENS = ("EditorUiPreview", "editor_ui_preview", "--editor-preview")


def _repo_files(root: Path) -> Iterable[Path]:
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [name for name in dirnames if name not in SKIP_DIR_NAMES]
        for filename in filenames:
            path = Path(dirpath) / filename
            if path.suffix in SOURCE_SUFFIXES:
                yield path


def _read_lines(path: Path) -> list[str]:
    try:
        return path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []


def _check_product_lab_includes(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("engine/")
        or rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("tests/")
    ):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        match = INCLUDE_RE.match(line)
        if not match:
            continue
        include_text = match.group(1)
        if '"labs/' in include_text:
            violations.append(
                Violation(
                    rel,
                    line_no,
                    include_text,
                    "product and tests must not include labs headers",
                )
            )
    return violations


def _is_comment_only(line: str) -> bool:
    return line.lstrip().startswith(("//", "/*", "*", "#pragma comment"))


def _check_native_ui_source(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []
    if rel in NATIVE_UI_ALLOWED_PATHS or any(rel.startswith(prefix) for prefix in NATIVE_UI_ALLOWED_PREFIXES):
        return []
    if not any(rel.startswith(prefix) for prefix in NATIVE_UI_PRODUCTION_PREFIXES + NATIVE_UI_TEST_PREFIXES):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        for pattern, description in NATIVE_UI_PATTERNS:
            if pattern.search(line):
                violations.append(Violation(rel, line_no, line.strip(), description))
    return violations


def _check_dgui_native_seams(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if path.suffix not in NATIVE_SOURCE_SUFFIXES or not rel.startswith("engine/ui/dgui/"):
        return []

    violations: list[Violation] = []
    is_public_header = (
        path.suffix in {".h", ".hpp", ".inl"}
        and not rel.startswith("engine/ui/dgui/internal/")
    )
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        if is_public_header and DGUI_NATIVE_HEADER_PATTERN.search(line):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "DGUI public headers must not expose native UI headers",
                )
            )
        if rel != DGUI_NATIVE_STYLE_OWNER and DGUI_NATIVE_STYLE_PATTERN.search(line):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "raw native style stack operations belong only to dgui_native_style.cpp",
                )
            )
        if (
            rel != DGUI_NATIVE_INTERACTION_OWNER
            and DGUI_NATIVE_INTERACTION_PATTERN.search(line)
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "raw native item interaction queries belong only to dgui_native_interaction.cpp",
                )
            )
    return violations


def _check_native_ui_cmake(path: Path, root: Path) -> list[Violation]:
    if path.name != "CMakeLists.txt":
        return []
    rel = path.relative_to(root).as_posix()
    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line) or line.lstrip().startswith("#"):
            continue
        if "find_package(imgui" not in line and "imgui::imgui" not in line:
            continue
        if rel not in ALLOWED_IMGUI_CMAKE_PATHS:
            violations.append(
                Violation(rel, line_no, line.strip(),
                          "only the DGUI/backend native targets and their explicit tests may use imgui::imgui")
            )
            continue
        if rel.startswith("engine/ui/") and "imgui::imgui" in line and "PRIVATE" not in line:
            violations.append(
                Violation(rel, line_no, line.strip(),
                          "production native ImGui dependency must remain PRIVATE")
            )
    return violations


def _check_public_ui_draw_context(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in {".h", ".hpp", ".inl"}:
        return []
    rel = path.relative_to(root).as_posix()
    if not any(rel.startswith(prefix) for prefix in UI_DRAW_CONTEXT_PUBLIC_PREFIXES):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        if "UiDrawContext" in line or "ui_draw_context" in line:
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "Widget and surface public headers must use DGUI frame/context contracts, not UiDrawContext",
                )
            )
    return violations


def _check_dgui_internal_includes(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []
    rel = path.relative_to(root).as_posix()
    if any(rel.startswith(prefix) for prefix in DGUI_INTERNAL_ALLOWED_PREFIXES):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        if DGUI_INTERNAL_INCLUDE_RE.search(line):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "upper UI layers must not include DGUI internal headers",
                )
            )
    return violations


def _check_backend_frame_api_bypass(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []
    rel = path.relative_to(root).as_posix()
    if rel in BACKEND_FRAME_API_ALLOWED_PATHS:
        return []
    if not any(rel.startswith(prefix) for prefix in BACKEND_FRAME_API_SCAN_PREFIXES):
        return []

    lines = _read_lines(path)
    text = "\n".join(lines)
    if (
        "imgui_backend::ImGuiBackend" not in text
        and "engine/ui/imgui_backend/imgui_backend.h" not in text
    ):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(lines, start=1):
        if _is_comment_only(line):
            continue
        for pattern, api_name in BACKEND_FRAME_API_PATTERNS:
            if pattern.search(line):
                violations.append(
                    Violation(
                        rel,
                        line_no,
                        line.strip(),
                        f"product code must use EditorUiFrameSession instead of calling ImGuiBackend::{api_name} directly",
                    )
                )
    return violations


def _check_low_level_dgui_helpers(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []
    rel = path.relative_to(root).as_posix()
    if not any(rel.startswith(prefix) for prefix in LOW_LEVEL_DGUI_HELPER_SCAN_PREFIXES):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        for pattern, description in LOW_LEVEL_DGUI_HELPER_PATTERNS:
            if pattern.search(line):
                violations.append(Violation(rel, line_no, line.strip(), description))
    return violations


def _check_dgui_canvas_public_contract(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in {".h", ".hpp", ".inl"}:
        return []
    rel = path.relative_to(root).as_posix()
    if rel != DGUI_CANVAS_PUBLIC_CONTRACT_PATH:
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        for pattern, description in DGUI_CANVAS_FORBIDDEN_PUBLIC_PATTERNS:
            if pattern.search(line):
                violations.append(Violation(rel, line_no, line.strip(), description))
    return violations


def _check_project_manager_surface_internal_includes(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("labs/")
    ):
        return []

    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        match = INCLUDE_RE.match(line)
        if not match:
            continue
        include_text = match.group(1)
        include_path = include_text.strip('<>"')
        if include_path in PROJECT_MANAGER_SURFACE_INTERNAL_HEADERS:
            violations.append(
                Violation(
                    rel,
                    line_no,
                    include_text,
                    "product and lab code must not include ProjectManagerSurface internal seams",
                )
            )
    return violations


def _check_literal_patterns(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for path in _repo_files(root):
        rel = path.relative_to(root).as_posix()
        for rule in DIRECTORY_PATTERN_RULES:
            if not rel.startswith(rule.rel_prefix):
                continue
            for line_no, line in enumerate(_read_lines(path), start=1):
                for pattern, description in rule.patterns:
                    if pattern in PROJECT_MANAGER_SURFACE_PATTERN_EXCEPTIONS.get(rel, set()):
                        continue
                    if pattern in line:
                        violations.append(Violation(rel, line_no, pattern, description))
    for rule in FILE_PATTERN_RULES:
        path = root / rule.rel_path
        if not path.exists():
            continue
        for line_no, line in enumerate(_read_lines(path), start=1):
            for pattern, description in rule.patterns:
                if pattern in line:
                    violations.append(Violation(rule.rel_path, line_no, pattern, description))
    return violations


def _check_duplicate_project_manager_surface_files(path: Path, root: Path) -> list[Violation]:
    rel = path.relative_to(root).as_posix()
    if not (
        rel.startswith("engine/")
        or rel.startswith("editor-app/")
        or rel.startswith("runtime-app/")
        or rel.startswith("labs/")
    ):
        return []
    if rel in ALLOWED_PROJECT_MANAGER_SURFACE_PATHS:
        return []
    if rel.startswith(PROJECT_MANAGER_SURFACE_IMPLEMENTATION_PREFIX):
        return []
    if not path.stem.startswith("project_manager_surface"):
        return []
    return [
        Violation(
            rel,
            1,
            path.name,
            "ProjectManagerSurface must have one shared implementation in engine/ui/editor_surfaces",
        )
    ]


def _check_project_manager_surface_public_renderer(root: Path) -> list[Violation]:
    definitions: list[tuple[str, int]] = []
    has_shared_surface_implementation = False
    for path in _repo_files(root):
        rel = path.relative_to(root).as_posix()
        if not rel.startswith(PROJECT_MANAGER_SURFACE_IMPLEMENTATION_PREFIX):
            continue
        has_shared_surface_implementation = True
        if path.suffix not in {".cc", ".cpp"}:
            continue
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for match in PROJECT_MANAGER_SURFACE_DEFINITION_RE.finditer(text):
            definitions.append((rel, text.count("\n", 0, match.start()) + 1))

    if not has_shared_surface_implementation:
        return []
    if (
        len(definitions) == 1
        and definitions[0][0] == PROJECT_MANAGER_SURFACE_PUBLIC_IMPLEMENTATION_PATH
    ):
        return []
    if not definitions:
        return [
            Violation(
                PROJECT_MANAGER_SURFACE_PUBLIC_IMPLEMENTATION_PATH,
                1,
                "DrawProjectManagerSurface",
                "ProjectManagerSurface must have exactly one public renderer definition",
            )
        ]
    return [
        Violation(
            rel,
            line,
            "DrawProjectManagerSurface",
            "ProjectManagerSurface must have exactly one public renderer definition in project_manager_surface.cpp",
        )
        for rel, line in definitions
    ]


def _check_ui_remediation_contracts(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []

    rel = path.relative_to(root).as_posix()
    lines = _read_lines(path)
    violations: list[Violation] = []

    for line_no, line in enumerate(lines, start=1):
        if _is_comment_only(line):
            continue

        if rel.startswith("engine/") and any(token in line for token in APP_OWNED_PM_MOCK_TOKENS):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "app-owned Project Manager mock data and dev scenarios must not enter engine targets",
                )
            )

        if (
            any(rel.startswith(prefix) for prefix in ("engine/", "editor-app/", "runtime-app/", "labs/"))
            and rel not in PROJECT_MANAGER_SURFACE_ALLOWED_PATHS
            and not rel.startswith(PROJECT_MANAGER_SURFACE_ALLOWED_PREFIXES)
            and any(token in line for token in PROJECT_MANAGER_SURFACE_RENDERER_TOKENS)
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "Project Manager rendering is confined to the formal surface route",
                )
            )

        if rel in RENDER_PATH_IMPLEMENTATION_PATHS:
            if "ImGuiBackend" in line or "UiBackendFinalizedFrameToken" in line:
                violations.append(
                    Violation(
                        rel,
                        line_no,
                        line.strip(),
                        "render paths must delegate backend and finalized-frame ownership to EditorProductUiHost",
                    )
                )

        for legacy_symbol in R9_LEGACY_SYMBOL_RULES.get(rel, ()):
            if legacy_symbol in line:
                violations.append(
                    Violation(
                        rel,
                        line_no,
                        legacy_symbol,
                        "UI migration compatibility overloads must not be reintroduced",
                    )
                )

        if (
            (rel.startswith("engine/") or rel.startswith("editor-app/") or rel.startswith("runtime-app/"))
            and not any(rel.startswith(prefix) for prefix in NATIVE_FONT_ATLAS_ALLOWED_PREFIXES)
            and any(token in line for token in NATIVE_FONT_ATLAS_TOKENS)
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "native font-atlas access is private to DGUI and the ImGui backend",
                )
            )

        if "RequestUnregister" in line and re.search(
            r"RequestUnregister\w*\s*\([^)]*(?:serial|frameSerial|RenderFrameSerial)", line
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "texture unregister APIs must not accept caller-supplied frame serials",
                )
            )

    return violations


def _check_ui_environment_ownership(path: Path, root: Path) -> list[Violation]:
    if path.suffix not in NATIVE_SOURCE_SUFFIXES:
        return []

    rel = path.relative_to(root).as_posix()
    violations: list[Violation] = []
    for line_no, line in enumerate(_read_lines(path), start=1):
        if _is_comment_only(line):
            continue
        if (
            any(rel.startswith(prefix) for prefix in UI_SCALE_QUERY_SCAN_PREFIXES)
            and rel != UI_SCALE_QUERY_OWNER
            and "GetDisplayScale(" in line
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "EditorProductUiHost is the sole product UI display-scale query owner",
                )
            )
        if any(rel.startswith(prefix) for prefix in PRODUCT_FONT_RESOLUTION_SCAN_PREFIXES):
            for token in PRODUCT_FONT_RESOLUTION_TOKENS:
                if token in line:
                    violations.append(
                        Violation(
                            rel,
                            line_no,
                            line.strip(),
                            "product surfaces must consume theme font roles instead of resolving private fonts",
                        )
                    )
        if rel == "engine/ui/ui_runtime/ui_draw_context.h" and (
            "IUiFontResolver" in line or "fontResolver" in line
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "UiDrawContext must expose the immutable scale environment, not a raw font resolver",
                )
            )
        if (
            any(rel.startswith(prefix) for prefix in UPPER_UI_FRAMEBUFFER_SCALE_SCAN_PREFIXES)
            and "FramebufferScale(" in line
        ):
            violations.append(
                Violation(
                    rel,
                    line_no,
                    line.strip(),
                    "upper UI layers must leave physical-pixel projection to DGUI",
                )
            )
    return violations


def _check_removed_editor_preview_path(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    preview_root = root / OBSOLETE_EDITOR_PREVIEW_PREFIX
    if preview_root.exists():
        violations.append(
            Violation(
                OBSOLETE_EDITOR_PREVIEW_PREFIX,
                1,
                OBSOLETE_EDITOR_PREVIEW_PREFIX,
                "the obsolete Editor preview product path must not be recreated",
            )
        )
    for path in _repo_files(root):
        rel = path.relative_to(root).as_posix()
        if not (
            rel.startswith("editor-app/")
            or rel.startswith("tests/")
            or rel.startswith("tools/")
        ):
            continue
        for line_no, line in enumerate(_read_lines(path), start=1):
            if _is_comment_only(line):
                continue
            for token in OBSOLETE_EDITOR_PREVIEW_TOKENS:
                if token in line:
                    violations.append(
                        Violation(
                            rel,
                            line_no,
                            line.strip(),
                            "the obsolete Editor preview route must not return as a second product UI",
                        )
                    )
    return violations


def check_root(root: Path) -> list[Violation]:
    violations: list[Violation] = []
    for path in _repo_files(root):
        violations.extend(_check_product_lab_includes(path, root))
        violations.extend(_check_native_ui_source(path, root))
        violations.extend(_check_dgui_native_seams(path, root))
        violations.extend(_check_native_ui_cmake(path, root))
        violations.extend(_check_public_ui_draw_context(path, root))
        violations.extend(_check_dgui_internal_includes(path, root))
        violations.extend(_check_backend_frame_api_bypass(path, root))
        violations.extend(_check_low_level_dgui_helpers(path, root))
        violations.extend(_check_dgui_canvas_public_contract(path, root))
        violations.extend(_check_project_manager_surface_internal_includes(path, root))
        violations.extend(_check_duplicate_project_manager_surface_files(path, root))
        violations.extend(_check_ui_remediation_contracts(path, root))
        violations.extend(_check_ui_environment_ownership(path, root))
    violations.extend(_check_literal_patterns(root))
    violations.extend(_check_project_manager_surface_public_renderer(root))
    violations.extend(_check_removed_editor_preview_path(root))
    return violations


def main() -> int:
    parser = argparse.ArgumentParser(description="Check editor UI architecture boundaries")
    parser.add_argument("--root", default=None, help="Project root directory")
    args = parser.parse_args()

    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    if not root.is_dir():
        print(f"Error: root directory not found: {root}", file=sys.stderr)
        return 1

    print(f"Checking UI architecture boundaries in: {root}")
    violations = check_root(root)
    if violations:
        print(f"FOUND {len(violations)} VIOLATION(S):\n")
        for violation in violations:
            print(f"  {violation.file}:{violation.line}")
            print(f"    {violation.text}")
            print(f"    Rule: {violation.description}")
            print()
        return 1

    print("All UI architecture boundaries clean. No violations found.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
