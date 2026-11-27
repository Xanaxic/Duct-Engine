from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import pytest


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


def test_project_manager_render_path_widget_family_duplication_is_rejected(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "void Draw() { DuctPanelHeader(); DuctFeedbackBanner(); BeginPopupModal(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("surface shell" in violation.description for violation in violations)
    assert any("feedback banners" in violation.description for violation in violations)
    assert any("modal UI" in violation.description for violation in violations)


def test_project_manager_render_path_generic_renderer_call_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "void Draw() { project_manager::DrawSurface(context, model); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any(
        "must delegate through the app-private surface route" in violation.description
        for violation in violations
    )


def test_app_surface_renderer_owner_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_surface.cpp",
        "void DrawSettingsPreview() { project_manager::DrawSurface(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("one shared implementation" in violation.description for violation in violations)


def test_duplicate_project_manager_surface_file_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/ui/dgui_lab/windows/project_manager_surface.cpp",
        "void DrawSurfaceCopy() {}\n",
    )

    violations = module.check_root(tmp_path)

    assert any("one shared implementation" in violation.description for violation in violations)


def test_project_manager_surface_named_tests_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "tests/unit/editor_surfaces/test_project_manager_surface_style.cpp",
        "void Test() {}\n",
    )

    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/project_manager_surface.cpp",
        "auto DrawSurface() -> int { return 0; }\n",
    )

    assert module.check_root(tmp_path) == []


def test_product_and_lab_include_of_project_manager_internal_actions_is_rejected(
    tmp_path: Path,
) -> None:
    module = _load_module()
    includes = (
        (
            "editor-app/app/manager/project_manager_render_path.cpp",
            "project_manager_surface_actions_internal.h",
        ),
        (
            "labs/native_chrome_lab/project_manager_internal_actions_window.cpp",
            "project_manager/project_manager_surface_internal.h",
        ),
        (
            "runtime-app/project_manager_internal_controls.cpp",
            "project_manager/project_manager_surface_controls_internal.h",
        ),
    )
    for rel, header in includes:
        _write(
            tmp_path / rel,
            f'#include "engine/ui/editor_surfaces/{header}"\n',
        )

    violations = module.check_root(tmp_path)

    assert sum("internal seams" in violation.description for violation in violations) == 3


def test_project_manager_internal_actions_tests_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "tests/unit/editor_surfaces/test_project_manager_surface_intent.cpp",
        '#include "engine/ui/editor_surfaces/'
        'project_manager_surface_actions_internal.h"\n',
    )

    assert module.check_root(tmp_path) == []


@pytest.mark.parametrize(
    "path",
    (
        "engine/ui/editor_surfaces/project_manager_surface.h",
        "engine/ui/editor_surfaces/project_manager/project_manager_surface.cpp",
    ),
)
def test_shared_surface_product_logic_is_rejected(tmp_path: Path, path: str) -> None:
    module = _load_module()
    _write(tmp_path / path, "void Draw() { ProjectManagerController controller; RequestQuit(); }\n")

    violations = module.check_root(tmp_path)

    assert any("controller logic" in violation.description for violation in violations)
    assert any("application lifetime" in violation.description for violation in violations)


def test_feature_split_surface_product_logic_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/project_manager_surface.cpp",
        "auto DrawSurface() -> int { return 0; }\n",
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/pages/project_manager_surface_projects.cpp",
        "void DrawProjects() { ProjectManagerController controller; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("controller logic" in violation.description for violation in violations)


def test_missing_public_surface_renderer_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/pages/project_manager_surface_projects.cpp",
        "void DrawProjects() {}\n",
    )

    violations = module.check_root(tmp_path)

    assert any("exactly one public renderer" in violation.description for violation in violations)


def test_second_public_surface_renderer_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/project_manager_surface.cpp",
        "auto DrawSurface() -> int { return 0; }\n",
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/pages/project_manager_surface_projects.cpp",
        "auto DrawSurface() -> int { return 0; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("exactly one public renderer" in violation.description for violation in violations)


def test_clean_expected_split_has_no_violations(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        '#include "editor-app/app/manager/project_manager_surface_route.h"\n',
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/project_manager_surface.cpp",
        "auto DrawSurface() -> int { return 0; }\n",
    )
    _write(
        tmp_path / "engine/ui/editor_surfaces/project_manager/pages/project_manager_surface_projects.cpp",
        "void DrawProjects() {}\n",
    )
    _write(
        tmp_path
        / "engine/ui/editor_surfaces/project_manager/project_manager_surface_actions_internal.cpp",
        "void ApplyProjectManagerIntent() {}\n",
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


def test_upper_layer_framebuffer_scale_projection_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_text_snap.cpp",
        "float Snap(DguiCanvas& canvas) { return canvas.FramebufferScale(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("physical-pixel projection" in violation.description for violation in violations)


def test_dgui_owns_framebuffer_scale_projection(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_canvas.cpp",
        "float Scale() { return FramebufferScale(); }\n",
    )

    assert module.check_root(tmp_path) == []


def test_dgui_native_implementation_is_explicitly_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/dgui/dgui_native.cpp", "#include <imgui.h>\nvoid Draw() { ImGui::Button(\"x\"); }\n")

    assert module.check_root(tmp_path) == []


def test_host_input_lifecycle_test_can_observe_native_state(tmp_path: Path) -> None:
    module = _load_module()
    native = "#include <imgui.h>\nbool Held() { return ImGui::GetIO().KeyCtrl; }\n"
    _write(tmp_path / "tests/unit/editor_app/startup/test_editor_product_ui_host.cpp", native)
    assert module.check_root(tmp_path) == []

    _write(tmp_path / "editor-app/app/render/editor_product_ui_host.cpp", native)
    violations = module.check_root(tmp_path)
    assert len(violations) == 2
    assert all(violation.file.startswith("editor-app/") for violation in violations)


def test_uncertified_lab_native_ui_access_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/uncertified_lab/render_path.cpp",
        "#include <imgui.h>\nvoid Draw() { ImGui::Button(\"x\"); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("must not include Dear ImGui" in violation.description for violation in violations)


def test_certified_lab_native_ui_access_is_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "labs/native_chrome_lab/native_chrome_lab_render_path.cpp",
        "#include <imgui.h>\nvoid Draw() { ImGui::Button(\"x\"); }\n",
    )

    assert module.check_root(tmp_path) == []


def test_dgui_native_style_stack_has_one_owner(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_controls.cpp",
        "void Draw() { ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, 0.0F); }\n",
    )
    _write(
        tmp_path / "engine/ui/dgui/internal/dgui_native_style.cpp",
        "void Draw() { ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, 0.0F); }\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("style stack operations" in violation.description for violation in violations) == 1


def test_dgui_native_item_interaction_has_one_owner(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_widgets.cpp",
        "bool Hovered() { return ImGui::IsItemHovered(); }\n",
    )
    _write(
        tmp_path / "engine/ui/dgui/internal/dgui_native_interaction.cpp",
        "bool Hovered() { return ImGui::IsItemHovered(); }\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("item interaction queries" in violation.description for violation in violations) == 1


def test_dgui_public_header_must_not_include_native_ui(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/dgui/dgui_controls.h", "#include <imgui.h>\n")
    _write(tmp_path / "engine/ui/dgui/internal/dgui_native_window.h", "#include <imgui.h>\n")

    violations = module.check_root(tmp_path)

    assert sum("public headers" in violation.description for violation in violations) == 1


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
        'project_manager_mock_catalog.h"\n'
        "auto content = ProjectManagerMockContentView();\n",
    )

    violations = module.check_root(tmp_path)

    assert any("app-owned Project Manager mock data" in violation.description for violation in violations)


def test_engine_cannot_own_project_manager_mock_intent_handler(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_mock_handler.cpp",
        "class ProjectManagerMockIntentHandler;\n",
    )

    violations = module.check_root(tmp_path)

    assert any("app-owned Project Manager mock data" in violation.description for violation in violations)


def test_render_paths_cannot_reclaim_backend_or_surface_ownership(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_render_path.cpp",
        "ImGuiBackend backend;\nproject_manager::DrawSurface();\n"
        "UiBackendFinalizedFrameToken finalized;\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("finalized-frame ownership" in violation.description for violation in violations) == 2
    assert any("formal surface route" in violation.description for violation in violations)


@pytest.mark.parametrize(
    "filename",
    (
        "editor_render_path.cpp",
        "editor_render_path_frame.cpp",
        "editor_render_path_internal.h",
        "editor_render_path_tick.cpp",
    ),
)
def test_editor_render_path_units_delegate_backend_ownership(tmp_path: Path, filename: str) -> None:
    module = _load_module()
    render_path = f"editor-app/app/render/{filename}"
    _write(
        tmp_path / render_path,
        "ImGuiBackend backend;\nUiBackendFinalizedFrameToken finalized;\n",
    )

    violations = module.check_root(tmp_path)

    assert sum(
        v.file == render_path and "finalized-frame ownership" in v.description for v in violations
    ) == 2


def test_project_manager_surface_symbols_are_confined_to_formal_route(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/manager/project_manager_surface_route.cpp",
        "project_manager::DrawSurface();\nProjectManagerSurfaceState state;\n",
    )
    _write(
        tmp_path / "editor-app/app/manager/illegal_surface_owner.cpp",
        "project_manager::DrawSurface();\n",
    )

    violations = module.check_root(tmp_path)

    assert not any(
        violation.file.endswith("project_manager_surface_route.cpp") for violation in violations
    )
    assert any(
        violation.file.endswith("illegal_surface_owner.cpp")
        and "formal surface route" in violation.description
        for violation in violations
    )


def test_caller_supplied_unregister_serial_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/imgui_backend/illegal_unregister.h",
        "auto RequestUnregister(UiTextureHandle id, std::uint64_t frameSerial);\n",
    )

    violations = module.check_root(tmp_path)

    assert any("caller-supplied frame serials" in violation.description for violation in violations)


def test_only_product_ui_host_may_query_product_display_scale(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/render/editor_render_path.cpp",
        "auto scale = window.GetDisplayScale();\n",
    )
    _write(
        tmp_path / "editor-app/app/render/editor_product_ui_host.cpp",
        "auto scale = window.GetDisplayScale();\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("sole product UI display-scale" in v.description for v in violations) == 1
    assert any(v.file.endswith("editor_render_path.cpp") for v in violations)


def test_product_surface_private_font_resolution_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/product/private_typography.cpp",
        "void Build(IUiFontResolver& fontResolver) { fontResolver.ResolveFont({}); }\n",
    )

    violations = module.check_root(tmp_path)

    assert any("consume theme font roles" in v.description for v in violations)


def test_ui_draw_context_raw_font_resolver_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/ui_runtime/ui_draw_context.h",
        "struct UiDrawContext { IUiFontResolver* fontResolver; };\n",
    )

    violations = module.check_root(tmp_path)

    assert any("immutable scale environment" in v.description for v in violations)


def test_obsolete_editor_preview_route_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/preview/editor_ui_preview_surface.cpp",
        "void DrawEditorUiPreview() {}\n",
    )

    violations = module.check_root(tmp_path)

    assert any("obsolete Editor preview" in v.description for v in violations)


def test_widget_integer_identity_is_rejected(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_widgets/illegal_widget.h",
        "struct NumericWidgetId { std::uint32_t value; };\n"
        "struct WidgetDesc { std::uint64_t controlId; };\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("widget identity" in v.description for v in violations) == 2


def test_canvas_scope_identity_is_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/dgui/dgui_canvas.h",
        "struct ClipScope { std::uint64_t scopeId_; };\n",
    )

    assert module.check_root(tmp_path) == []


def test_duplicate_ui_helper_definitions_are_rejected_but_calls_are_allowed(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/illegal_geometry.cpp",
        "auto IsFiniteRect(DguiRect rect) noexcept -> bool { return true; }\n"
        "auto Draw() { return dgui::CenterInRect({}, {}); }\n",
    )

    violations = module.check_root(tmp_path)

    assert sum("canonical DGUI owner" in v.description for v in violations) == 1


def test_changed_ui_numeric_audit_is_report_only(tmp_path: Path, monkeypatch) -> None:
    module = _load_module()
    _write(
        tmp_path / "engine/ui/editor_surfaces/example.cpp",
        "struct LocalStyle {};\nvoid Draw() { HitTarget(); AddRect(8.0F); }\n",
    )
    monkeypatch.setattr(
        module,
        "_git_added_ui_lines",
        lambda _root, _base: [
            ("engine/ui/editor_surfaces/example.cpp", 1, "struct LocalStyle {};"),
            (
                "engine/ui/editor_surfaces/example.cpp",
                2,
                "void Draw() { HitTarget(); AddRect(8.0F); }",
            ),
        ],
    )

    findings = module.audit_changed_ui(tmp_path, "base")

    assert any("numeric literal" in finding.description for finding in findings)
    assert any("local UI style struct" in finding.description for finding in findings)
    assert any("control ownership" in finding.description for finding in findings)


def test_audit_findings_do_not_change_cli_exit_code(tmp_path: Path, monkeypatch) -> None:
    module = _load_module()
    monkeypatch.setattr(
        module,
        "audit_changed_ui",
        lambda _root, _base: [module.AuditFinding("surface.cpp", 7, "8.0F", "review")],
    )
    monkeypatch.setattr(sys, "argv", [str(MODULE_PATH), "--root", str(tmp_path), "--audit-base", "base"])

    assert module.main() == 0


@pytest.mark.parametrize(
    "filename",
    (
        "editor_workspace_state.h",
        "editor_workspace_session.cpp",
        "editor_workspace_session_internal.h",
        "editor_workspace_docking.cpp",
        "editor_workspace_gestures.cpp",
    ),
)
def test_workspace_layout_boundary_reports_cross_boundary_types(tmp_path: Path, filename: str) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace" / filename,
        "struct InvalidWorkspaceState {\n"
        "    EditorDockRegion region;\n"
        "    EditorWorkspaceKind workspaceKind;\n"
        "    DguiDockHostId dockHost;\n"
        "    ImGuiDockNode* dockNode;\n"
        "    DguiDockSemanticNodeId semanticNode;\n"
        "    EditorWindowHostId nativeHost;\n"
        "    DguiScopedDockLayoutBlob layoutBlob;\n"
        "    std::uint64_t runtimeId;\n"
        "};\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "Workspace layout state uses product tree nodes" in descriptions
    assert "Scene workspace policy owns product placement rules" in descriptions
    assert "Immediate Dock View owns DGUI interaction" in descriptions
    assert "The native UI backend owns ImGui dock implementation" in descriptions
    assert "Workspace layout state uses NodeId for node identity" in descriptions
    assert "Window host identity belongs to the platform adapter" in descriptions
    assert "Workspace persistence serializes product state" in descriptions
    assert "Workspace layout identity uses StableKey, NodeId, and revision" in descriptions


def test_workspace_layout_boundary_checks_comments(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_session.cpp",
        "// Region stores DguiDock topology blob.\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "Workspace layout state uses product tree nodes" in descriptions
    assert "Immediate Dock View owns DGUI interaction" in descriptions
    assert "Workspace persistence serializes product state" in descriptions


def test_workspace_layout_boundary_checks_pane_registry_contract(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_pane_registry.h",
        "struct EditorPaneDescriptor { EditorDockRegion region; DguiDockHostId dockHost; };\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "Workspace layout state uses product tree nodes" in descriptions
    assert "Immediate Dock View owns DGUI interaction" in descriptions


def test_workspace_layout_boundary_checks_scene_layout_defaults(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path
        / "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h",
        "struct SceneDefaults { DguiDockHostId dockHost; };\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "Immediate Dock View owns DGUI interaction" in descriptions


def test_workspace_layout_boundary_checks_accepted_state_contract(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_accepted_state.h",
        "struct AcceptedState { DguiDockHostId dockHost; };\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "Immediate Dock View owns DGUI interaction" in descriptions


def test_workspace_layout_boundary_accepts_domain_host_id(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_intent.h",
        "enum class HostKind : unsigned char { Primary, Floating, Outside };\n"
        "struct HostId {\n"
        "    HostKind kind = HostKind::Primary;\n"
        "    static constexpr auto Primary() noexcept -> HostId { return {}; }\n"
        "};\n"
        "struct PressPaneTabIntent { HostId pointerHost{}; };\n",
    )
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_session.h",
        "auto HitTest(HostId pointerHost) -> int;\n",
    )

    assert module.check_root(tmp_path) == []


def test_workspace_layout_boundary_accepts_product_state_types(tmp_path: Path) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_state.h",
        "struct EditorPaneStableKey {};\n"
        "struct NodeId {};\n"
        "struct BinarySplit { NodeId first; NodeId second; float ratio; };\n"
        "struct PaneGroup { EditorPaneStableKey active; };\n"
        "struct EditorWorkspaceState { NodeId primaryRoot; };\n",
    )
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_session.cpp",
        "void CommitPreparedProposal() {}\n",
    )

    assert module.check_root(tmp_path) == []


def test_immediate_dock_view_boundary_rejects_layout_owners_and_native_topology(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_composition.h",
        '#include "editor_workspace_session.h"\n'
            "struct InvalidComposition {\n"
        "    workspace::Session* session;\n"
        "    EditorWorkspaceSession* leftoverSession;\n"
        "    EditorWorkspaceInteractionState interaction;\n"
        "    Candidate candidate;\n"
        "    EditorPaneRuntime* paneRuntime;\n"
        "    DguiDockRuntime* dockRuntime;\n"
        "    ImGuiDockNode* dockNode;\n"
        "};\n",
    )

    violations = module.check_root(tmp_path)

    descriptions = {violation.description for violation in violations}
    assert "The Workspace Session remains the only mutable layout owner" in descriptions
    assert "The Immediate Dock View consumes prepared read-only feedback" in descriptions
    assert "The Immediate Dock View does not consume candidate state" in descriptions
    assert "The frozen Pane Registry is the only Pane source" in descriptions
    assert "The Immediate Dock View does not consume native dock topology" in descriptions


def test_immediate_dock_view_boundary_accepts_read_only_composition_contract(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_composition.h",
        "struct FrameDesc {\n"
        "    const FrozenPaneRegistry& paneRegistry;\n"
        "    const AcceptedState& acceptedState;\n"
        "    const Geometry& geometry;\n"
        "    FeedbackView feedback;\n"
        "    dgui::Frame& frame;\n"
        "    HostId host = HostId::Primary();\n"
        "};\n",
    )
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_composition.cpp",
        '#include "editor_workspace_composition.h"\n'
        '#include "engine/ui/dgui/dgui_frame.h"\n'
        "auto ComposeFrame(const FrameDesc& desc) -> int { return 0; }\n",
    )

    assert module.check_root(tmp_path) == []


def test_immediate_dock_view_boundary_rejects_session_include_in_composition_source(
    tmp_path: Path,
) -> None:
    module = _load_module()
    _write(
        tmp_path / "editor-app/app/workspace/editor_workspace_composition.cpp",
        '#include "editor_workspace_session.h"\n'
        "auto Compose(workspace::Session& session) -> int { return 0; }\n",
    )

    violations = module.check_root(tmp_path)

    assert any(
        violation.description
        == "The Workspace Session remains the only mutable layout owner"
        for violation in violations
    )


def test_existing_dgui_font_and_pixel_primitives_are_allowed(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/editor_widgets/surface.cpp",
           "auto font = context.ResolveFont(ui_theme::FontRole::Body);\n"
           "auto rect = dgui::SnapRectToFramebufferPixelGrid(\n"
           "    {.min = origin, .max = {width, scale.Value()}},\n"
           "    canvas.FramebufferScale());\n"
           "dgui::DrawSurface(context, desc);\n")
    assert module.check_root(tmp_path) == []


def test_pixel_primitive_does_not_allow_caller_scale_arithmetic(tmp_path: Path) -> None:
    module = _load_module()
    _write(tmp_path / "engine/ui/editor_widgets/surface.cpp",
           "auto rect = dgui::SnapRectToFramebufferPixelGrid(rect, canvas.FramebufferScale() * 2);\n"
           "auto other = canvas.FramebufferScale();\n")
    violations = module.check_root(tmp_path)
    assert sum("physical-pixel projection" in v.description for v in violations) == 2


def test_workspace_tab_identity_is_a_narrow_domain_exception(tmp_path: Path) -> None:
    module = _load_module()
    identity = "struct WorkspaceTabId { std::uint64_t value; };\n"
    _write(tmp_path / "engine/ui/editor_widgets/duct_workspace_tab_strip.h", identity)
    _write(tmp_path / "engine/ui/editor_widgets/unrelated_widget.h", identity)
    violations = module.check_root(tmp_path)
    assert len(violations) == 1
    assert violations[0].file.endswith("unrelated_widget.h")


def test_native_authorization_agrees_with_include_checker(tmp_path: Path) -> None:
    from tools import check_include_boundaries as includes
    module = _load_module()
    for rel, allowed in (
        ("tests/unit/editor_app/scene/test_editor_dirty_document_dialog.cpp", True),
        ("tests/unit/editor_app/workspace/test_editor_workspace_composition.cpp", True),
        ("tests/unit/editor_app/scene/unreviewed_native.cpp", False),
        ("editor-app/app/product/native_modal.cpp", False),
        ("engine/ui/dgui/internal/native_modal.cpp", True),
    ):
        path = tmp_path / rel
        _write(path, "#include <imgui.h>\nvoid Input() { ImGui::GetIO(); }\n")
        assert (includes.check_file(path, tmp_path) == []) == allowed
        assert (module._check_native_ui_source(path, tmp_path) == []) == allowed
