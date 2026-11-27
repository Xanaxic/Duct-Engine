"""Narrow native UI authorization shared by the UI and include boundary checks."""

NATIVE_UI_ALLOWED_PREFIXES = (
    "engine/ui/dgui/",
    "engine/ui/imgui_backend/",
    "tests/unit/dgui/",
    "tests/unit/imgui_backend/",
    # These tests deliberately drive real ImGui input to verify public DGUI
    # widgets; production code remains forbidden from doing so.
    "tests/unit/editor_widgets/",
)

NATIVE_UI_ALLOWED_PATHS = {
    # Native input drives real product composition and modal behavior.
    "tests/unit/editor_app/scene/test_editor_dirty_document_dialog.cpp",
    "tests/unit/editor_app/workspace/test_editor_workspace_composition.cpp",
    # End-to-end input ownership proofs drive native input, then assert public product results.
    "tests/unit/editor_app/product/test_editor_product_projection.cpp",
    "tests/unit/editor_app/product/test_editor_product_play_input.cpp",
    "tests/unit/editor_app/product/test_editor_product_workbench_input.cpp",
    "tests/unit/editor_app/product/test_editor_product_viewport_menus.cpp",
    "tests/unit/editor_app/product/test_editor_product_command_menus.cpp",
    "tests/unit/editor_app/product/editor_product_path_fixture.cpp",
    "tests/unit/editor_app/product/editor_product_menu_fixture.cpp",
    # Host lifecycle integration verifies cancellation of native keys through the real backend.
    "tests/unit/editor_app/startup/test_editor_product_ui_host.cpp",
    "tests/unit/editor_surfaces/test_editor_asset_browser_surface_contract.cpp",
    "tests/unit/editor_surfaces/test_editor_work_tray_surface_contract.cpp",
    "labs/multi_window_lab/multi_window_lab_render_path.cpp",
    "labs/multi_window_lab/scripted_detach_redock.cpp",
    "labs/native_chrome_lab/native_chrome_lab_render_path.cpp",
    "tests/integration/rendering/rhi/test_imgui_backend_gpu.cpp",
    # Real GPU product regression drives layout Select input and verifies rendered viewport outputs.
    "tests/integration/application/test_editor_render_path_startup_failure_gpu.cpp",
}

NATIVE_UI_PRODUCTION_PREFIXES = (
    "engine/",
    "editor-app/",
    "runtime-app/",
    "labs/",
)

NATIVE_UI_TEST_PREFIXES = ("tests/",)

def native_ui_allowed(path: str) -> bool:
    return path in NATIVE_UI_ALLOWED_PATHS or path.startswith(NATIVE_UI_ALLOWED_PREFIXES)
