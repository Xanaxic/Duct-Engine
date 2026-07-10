from __future__ import annotations

import importlib.util
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "check_ui_architecture_boundaries.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("check_ui_architecture_boundaries", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def test_product_include_of_labs_header_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/illegal_lab_include.cpp",
        '#include "labs/ui/dgui_lab/workspace/dgui_lab_workspace.h"\n',
    )

    violations = module.check_root(tmp_path)

    assert any("must not include labs" in violation.description for violation in violations)


def test_project_manager_render_path_visual_duplication_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "void Draw() { DuctProjectRow(); SearchBox(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("rows must live" in violation.description for violation in violations)
    assert any("search UI must live" in violation.description for violation in violations)


def test_project_manager_render_path_widget_family_duplication_is_rejected(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "void Draw() { DuctPanelHeader(); DuctTextButton(); DuctFeedbackBanner(); "
        "DuctEmptyState(); BeginPopupModal(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("visual shell" in violation.description for violation in violations)
    assert any("action buttons" in violation.description for violation in violations)
    assert any("feedback banners" in violation.description for violation in violations)
    assert any("empty state" in violation.description for violation in violations)
    assert any("modal UI" in violation.description for violation in violations)


def test_visual_preview_settings_modal_is_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_visual_preview.cpp",
        'void DrawSettingsPreview() { BeginPopupModal("Settings##preview"); }\n',
    )

    assert module.check_root(tmp_path) == []


def test_legacy_dgui_lab_workspace_path_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/workspace/dgui_lab_workspace_surfaces.cpp",
        'void Draw() { BeginPopupModal("New Project##manager_new"); }\n',
    )

    violations = module.check_root(tmp_path)

    assert any("legacy DGUI Lab product shell" in violation.description for violation in violations)


def test_legacy_dgui_lab_project_shell_surfaces_are_rejected(tmp_path: Path) -> None:
    module = _load_module()
    for rel in (
        "labs/ui/dgui_lab/surfaces/project_manager_fixture.cpp",
        "labs/ui/dgui_lab/surfaces/project_manager_showcase_fixture.cpp",
        "labs/ui/dgui_lab/surfaces/editor_shell_lab_host.cpp",
        "labs/ui/dgui_lab/surfaces/chrome_visual_matrix.cpp",
        "labs/ui/dgui_lab/windows/widget_inspector_window.cpp",
    ):
        _write(tmp_path / rel, "void LegacyShell() {}\n")

    violations = module.check_root(tmp_path)

    assert sum("legacy DGUI Lab product shell" in violation.description for violation in violations) == 5


def test_top_level_legacy_ui_lab_directory_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "labs/ui_lab/main.cpp", "int main() { return 0; }\n")

    violations = module.check_root(tmp_path)

    assert any("legacy DGUI Lab product shell" in violation.description for violation in violations)


def test_duplicate_project_manager_surface_file_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/windows/project_manager_surface.cpp",
        "void DrawProjectManagerSurfaceCopy() {}\n",
    )

    violations = module.check_root(tmp_path)

    assert any("one shared implementation" in violation.description for violation in violations)


def test_project_manager_surface_named_tests_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "tests/unit/editor_app/test_project_manager_surface_adapter.cpp",
        "void Test() {}\n",
    )

    assert module.check_root(tmp_path) == []


def test_product_and_lab_include_of_project_manager_surface_internal_actions_is_rejected(
    tmp_path: Path,
) -> None:
    module = _load_module()
    for rel in (
        "editor-app/app/manager/project_manager_render_path.cpp",
        "labs/ui/dgui_lab/windows/project_manager_internal_actions_window.cpp",
    ):
        _write(
            tmp_path / rel,
            '#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"\n',
        )

    violations = module.check_root(tmp_path)

    assert sum("internal action seam" in violation.description for violation in violations) == 2


def test_project_manager_surface_internal_actions_tests_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "tests/unit/editor_surfaces/test_project_manager_surface.cpp",
        '#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"\n',
    )

    assert module.check_root(tmp_path) == []


def test_shared_surface_product_logic_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager_surface.cpp",
        "void Draw() { ProjectManagerController controller; RequestQuit(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("controller logic" in violation.description for violation in violations)
    assert any("application lifetime" in violation.description for violation in violations)


def test_project_manager_empty_state_logo_placeholder_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager_surface.cpp",
        "void Draw() { DuctEmptyStateDesc{.iconRole = imgui_theme::EditorIconRole::DuctLogo, "
        ".hasIcon = true, .title = \"No recent projects\"}; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("empty state" in violation.description for violation in violations)
    assert any("logo placeholder" in violation.description for violation in violations)


def test_toolbar_gallery_logo_placeholder_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/windows/toolbar_gallery_window.cpp",
        "void Draw() { auto role = imgui_theme::EditorIconRole::DuctLogo; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("logo placeholder" in violation.description for violation in violations)


def test_button_gallery_logo_placeholder_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/windows/button_gallery_window.cpp",
        "void Draw() { auto role = imgui_theme::EditorIconRole::DuctLogo; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("logo placeholder" in violation.description for violation in violations)


def test_icon_gallery_brand_logo_preview_is_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/windows/icon_gallery_window.cpp",
        "void Draw() { auto role = imgui_theme::EditorIconRole::DuctLogo; }\n",
    )

    assert module.check_root(tmp_path) == []


def test_clean_expected_split_has_no_violations(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        '#include "engine/ui/editor_surfaces/project_manager_surface.h"\n',
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager_surface.cpp",
        "void DrawProjectManagerSurface() {}\n",
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager_surface_actions_internal.cpp",
        "void AppendActionColumnActions() {}\n",
    )

    assert module.check_root(tmp_path) == []
