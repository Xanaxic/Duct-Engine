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


def test_project_manager_render_path_generic_renderer_call_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "void Draw() { DrawProjectManagerSurface(context, model); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any(
        "formal route must use the visual renderer" in violation.description
        for violation in violations
    )


def test_legacy_app_preview_renderer_owner_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_visual_preview.cpp",
        "void DrawSettingsPreview() { DrawProjectManagerVisualPreview(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("dedicated preview route" in violation.description for violation in violations)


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
        "labs/native_chrome_lab/project_manager_internal_actions_window.cpp",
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


def test_upper_layer_direct_imgui_include_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "editor-app/app/illegal_native.cpp", "#include <imgui.h>\n")

    violations = module.check_root(tmp_path)

    assert any("must not include Dear ImGui" in violation.description for violation in violations)


def test_upper_layer_direct_imgui_call_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/editor_widgets/illegal_native.cpp", "void Draw() { ImGui::Button(\"x\"); }\n")

    violations = module.check_root(tmp_path)

    assert any("must not call Dear ImGui" in violation.description for violation in violations)


def test_dgui_native_implementation_is_explicitly_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/dgui/dgui_native.cpp", "#include <imgui.h>\nvoid Draw() { ImGui::Button(\"x\"); }\n")

    assert module.check_root(tmp_path) == []


def test_high_level_imgui_cmake_dependency_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/editor_widgets/CMakeLists.txt", "find_package(imgui CONFIG REQUIRED)\n")

    violations = module.check_root(tmp_path)

    assert any("native targets" in violation.description for violation in violations)


def test_backend_imgui_cmake_dependency_must_be_private(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/imgui_backend/CMakeLists.txt", "target_link_libraries(foo PUBLIC imgui::imgui)\n")

    violations = module.check_root(tmp_path)

    assert any("must remain PRIVATE" in violation.description for violation in violations)


def test_widget_and_surface_public_headers_must_not_expose_ui_draw_context(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_widgets/illegal_ui_draw_context.h",
        "#include \"engine/ui/ui_runtime/ui_draw_context.h\"\n"
        "void Draw(duct::ui_runtime::UiDrawContext& context);\n",
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_ui_draw_context.h",
        "struct Surface { duct::ui_runtime::UiDrawContext* context; };\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("must use DGUI frame/context" in violation.description for violation in violations) == 3


def test_upper_layer_dgui_internal_header_include_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_widgets/illegal_dgui_internal.cpp",
        '#include "engine/ui/dgui/internal/dgui_native_window.h"\n',
    )
    _write(
        tmp_path / "editor-app/app/workbench/illegal_dgui_internal.cpp",
        '#include "engine/ui/dgui/internal/dgui_context_internal.h"\n',
    )

    violations = module.check_root(tmp_path)

    assert sum("must not include DGUI internal" in violation.description for violation in violations) == 2


def test_dgui_internal_implementation_and_tests_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_frame.cpp",
        '#include "engine/ui/dgui/internal/dgui_context_internal.h"\n',
    )
    _write(
        tmp_path / "tests/unit/dgui/test_dgui_native_boundary.cpp",
        '#include "engine/ui/dgui/internal/dgui_native_window.h"\n',
    )

    assert module.check_root(tmp_path) == []


def test_product_imgui_backend_frame_api_bypass_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/render/illegal_backend_frame.cpp",
        '#include "engine/ui/imgui_backend/imgui_backend.h"\n'
        "void Draw(duct::imgui_backend::ImGuiBackend& backend, duct::platform::Window& window) {\n"
        "    auto token = backend.BeginFrame(window, 0.016F);\n"
        "    (void)backend.EndFrame(window, token.Unwrap());\n"
        "    (void)backend.AbortFrame(token.Unwrap());\n"
        "}\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("must use EditorUiFrameSession" in violation.description for violation in violations) == 3


def test_editor_ui_frame_session_may_call_backend_frame_api(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/render/editor_ui_frame_session.cpp",
        '#include "engine/ui/imgui_backend/imgui_backend.h"\n'
        "void Draw(duct::imgui_backend::ImGuiBackend& backend, duct::platform::Window& window) {\n"
        "    auto token = backend.BeginFrame(window, 0.016F);\n"
        "    (void)backend.EndFrame(window, token.Unwrap());\n"
        "    (void)backend.AbortFrame(token.Unwrap());\n"
        "}\n",
    )

    assert module.check_root(tmp_path) == []


def test_upper_layers_must_not_use_low_level_dgui_helpers(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_widgets/illegal_low_level_dgui.cpp",
        '#include "engine/ui/dgui/dgui_controls.h"\n'
        "void Draw(duct::dgui::DguiContext& context) {\n"
        "    (void)duct::dgui::SameLine(context);\n"
        "    (void)duct::dgui::TextUnformatted(context, \"raw\");\n"
        "}\n",
    )

    violations = module.check_root(tmp_path)

    assert any("semantic DGUI layout" in violation.description for violation in violations)
    assert any("semantic DGUI text" in violation.description for violation in violations)


def test_dgui_implementation_may_use_native_line_and_text_helpers(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_controls.cpp",
        '#include <imgui.h>\n'
        "void Draw() { ImGui::SameLine(); ImGui::TextUnformatted(\"raw\"); }\n",
    )

    assert module.check_root(tmp_path) == []


def test_dgui_canvas_public_api_must_not_reexpose_interaction_scopes(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_canvas.h",
        "class DguiCanvas {\n"
        "  auto BeginPopupScope() -> void;\n"
        "  auto TextInput() -> void;\n"
        "  auto KeyPressed() -> bool;\n"
        "};\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("geometry/draw-only" in violation.description for violation in violations) == 3


def test_dgui_canvas_public_api_must_not_reexpose_layout_controls(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_canvas.h",
        "class DguiCanvas {\n"
        "  auto SetCursorScreenPosition() -> void;\n"
        "  auto SetNextItemWidth() -> void;\n"
        "  auto SetNextWindowPosition() -> void;\n"
        "  auto SetNextWindowSize() -> void;\n"
        "  auto Spacing() -> void;\n"
        "  auto Dummy() -> void;\n"
        "};\n",
    )

    violations = module.check_root(tmp_path)

    assert (
        sum(
            "controls/layout belong in dgui_controls" in violation.description
            for violation in violations
        )
        == 6
    )


def test_dgui_canvas_draw_only_public_api_is_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_canvas.h",
        "class DguiCanvas {\n"
        "  auto AddRect() -> void;\n"
        "  auto AddTextClipped() -> void;\n"
        "  auto BeginClipScope() -> void;\n"
        "};\n",
    )

    assert module.check_root(tmp_path) == []


def test_engine_cannot_own_project_manager_preview_mock_data(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_preview_data.cpp",
        '#include "editor-app/app/manager/project_manager/mock/'
        'project_manager_visual_mock_catalog.h"\n'
        "auto content = ProjectManagerVisualMockContentView();\n",
    )

    violations = module.check_root(tmp_path)

    assert any("app-owned Project Manager preview" in violation.description for violation in violations)


def test_engine_cannot_own_project_manager_visual_mock_intent_handler(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_mock_handler.cpp",
        "class ProjectManagerVisualMockIntentHandler;\n",
    )

    violations = module.check_root(tmp_path)

    assert any("app-owned Project Manager preview" in violation.description for violation in violations)


def test_render_paths_cannot_reclaim_backend_or_preview_ownership(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "ImGuiBackend backend;\nDrawProjectManagerVisualPreview();\n"
        "UiBackendFinalizedFrameToken finalized;\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("finalized-frame ownership" in violation.description for violation in violations) == 2
    assert any("dedicated preview route" in violation.description for violation in violations)


def test_preview_renderer_symbols_are_confined_to_dedicated_route(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_visual_preview_route.cpp",
        "DrawProjectManagerVisualPreview();\nProjectManagerVisualPreviewState state;\n",
    )
    _write(
        tmp_path / "editor-app/app/manager/illegal_preview_owner.cpp",
        "DrawProjectManagerVisualPreview();\n",
    )

    violations = module.check_root(tmp_path)

    assert not any(
        violation.file.endswith("project_manager_visual_preview_route.cpp")
        for violation in violations
    )
    assert any(
        violation.file.endswith("illegal_preview_owner.cpp")
        and "dedicated preview route" in violation.description
        for violation in violations
    )


def test_r9_compatibility_symbols_and_unregister_serial_are_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_framework/viewport_panel.h",
        "auto Draw(ui_runtime::UiTextureHandle texture);\nbool MouseInside();\n",
    )
    _write(
        tmp_path / "engine/ui/imgui_backend/illegal_unregister.h",
        "auto RequestUnregister(UiTextureHandle id, std::uint64_t frameSerial);\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("compatibility overloads" in violation.description for violation in violations) == 2
    assert any("caller-supplied frame serials" in violation.description for violation in violations)
