duct_add_gtest(duct_test_editor_project_paths
    SOURCES test_editor_project_paths.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_bootstrap
    SOURCES test_editor_bootstrap.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_run_outcome
    SOURCES test_editor_run_outcome.cpp
    LIBS
        duct_editor_app
        duct_application
        duct_core
    LABELS "unit;editor_app;startup"
)

duct_add_gtest(duct_test_editor_startup_gates
    SOURCES test_editor_startup_gates.cpp
    LIBS
        duct_editor_app
        duct_application
        duct_core
    LABELS "unit;editor_app;startup"
)

duct_add_gtest(duct_test_editor_startup_visual_spec
    SOURCES test_editor_startup_visual_spec.cpp
    LIBS
        duct_editor_app
        duct_startup_presentation
        duct_core
    LABELS "unit;editor_app;startup"
)

duct_add_gtest(duct_test_editor_startup_session
    SOURCES test_editor_startup_session.cpp
    LIBS
        duct_editor_app
        duct_startup_presentation
        duct_application
        duct_core
    LABELS "unit;editor_app;startup"
)

duct_add_gtest(duct_test_project_manager
    SOURCES test_project_manager.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

target_compile_definitions(duct_test_project_manager PRIVATE
    DUCT_PROJECT_COMPAT_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/project_compat/v1"
)

duct_add_gtest(duct_test_project_manager_product_content
    SOURCES test_project_manager_product_content.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_product_session
    SOURCES test_project_manager_product_session.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_dialogs
    SOURCES test_project_manager_dialogs.cpp
    LIBS
        duct_editor_app
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_viewport_camera
    SOURCES test_editor_viewport_camera.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_chrome_controller
    SOURCES test_editor_chrome_controller.cpp
    LIBS
        duct_editor_app
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_document
    SOURCES test_editor_scene_document.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_document_controller
    SOURCES test_editor_scene_document_controller.cpp
    LIBS
        duct_editor_app
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)
target_compile_definitions(duct_test_editor_scene_document_controller PRIVATE
    DUCT_IRRADIANCE_SCENE_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/data/scene_compat/irradiance"
)

duct_add_gtest(duct_test_editor_scene_document_source
    SOURCES test_editor_scene_document_source.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_mock
    SOURCES
        test_project_manager_preview_scenarios.cpp
        test_project_manager_mock_catalog.cpp
        test_project_manager_mock_intent_handler.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_surface_route
    SOURCES test_project_manager_surface_route.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_product_ui_host
    SOURCES test_editor_product_ui_host.cpp
    LIBS duct_test_mock_rhi
        duct_editor_app
        duct_application
        duct_resource
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

set(DUCT_EDITOR_PRODUCT_PROJECTION_TEST_PROPERTIES)
if(UNIX AND NOT APPLE)
    list(APPEND DUCT_EDITOR_PRODUCT_PROJECTION_TEST_PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    )
endif()

duct_add_gtest(duct_test_editor_product_projection
    SOURCES
        test_editor_product_projection.cpp
        test_editor_product_play_input.cpp
        test_editor_product_workbench_input.cpp
        test_editor_product_viewport_menus.cpp
        test_editor_product_command_menus.cpp
        editor_product_path_fixture.cpp
        editor_product_menu_fixture.cpp
        test_editor_product_settings.cpp
        test_editor_product_floating_tool_windows.cpp
        test_editor_workspace_intent_accumulator.cpp
    LIBS duct_test_mock_rhi
        duct_editor_app
        duct_application
        duct_resource
        duct_core
    LABELS "unit;editor_app"
    PROPERTIES ${DUCT_EDITOR_PRODUCT_PROJECTION_TEST_PROPERTIES}
)

find_package(imgui CONFIG REQUIRED)
duct_add_gtest(duct_test_editor_dirty_document_dialog
    SOURCES test_editor_dirty_document_dialog.cpp
    LIBS
        duct_editor_app
        duct_editor_widgets
        duct_dgui
        duct_ui_theme
        duct_ui_runtime
        duct_core
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_viewport_picker
    SOURCES test_editor_viewport_picker.cpp
    LIBS
        duct_editor_app
        duct_application
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_resource
        duct_platform
        duct_core
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_viewport_input_router
    SOURCES test_editor_viewport_input_router.cpp
    LIBS
        duct_editor_app
        duct_editor_framework
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_input_ownership
    SOURCES test_editor_input_ownership.cpp
    LIBS
        duct_editor_app
        duct_editor_framework
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_panel_integration
    SOURCES test_editor_scene_panel_integration.cpp
    LIBS
        duct_editor_app
        duct_editor_tools
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_delete_integration
    SOURCES test_editor_delete_integration.cpp
    LIBS
        duct_editor_app
        duct_editor_documents
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_editing_closure_contracts
    SOURCES test_editor_scene_editing_closure_contracts.cpp
    LIBS
        duct_editor_app
        duct_resource
        duct_application
        duct_editor_framework
        duct_platform
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_inspector_interaction
    SOURCES test_editor_inspector_interaction.cpp
    LIBS
        duct_editor_app
        duct_editor_documents
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_camera
        duct_core
        duct_editor_surfaces
        duct_ui_theme
        duct_ui_runtime
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_gizmo_interaction
    SOURCES test_editor_gizmo_interaction.cpp
    LIBS
        duct_editor_app
        duct_editor_documents
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_core
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_edit_ownership
    SOURCES test_editor_scene_edit_ownership.cpp
    LIBS
        duct_editor_app
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_box_placement
    SOURCES test_editor_box_placement.cpp
    LIBS
        duct_editor_app
        duct_editor_documents
        duct_editor_tools
        duct_editor_framework
        duct_scene
        duct_ecs
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_utility_pane_integration
    SOURCES
        test_editor_utility_pane_integration.cpp
        test_editor_project_assets.cpp
        test_editor_project_asset_file_operations.cpp
        test_editor_project_mesh_placement.cpp
        test_editor_project_lighting_publication.cpp
            test_editor_lighting_bake.cpp test_ray_bake_scene.cpp
            test_editor_asset_browser_projector.cpp
            test_editor_asset_browser_operations.cpp
            test_editor_texture_thumbnail.cpp test_editor_asset_thumbnails.cpp
    LIBS duct_test_mock_rhi
        duct_editor_app
        duct_asset_importer_core
        duct_core
    LABELS "unit;editor_app"
)
target_compile_options(duct_test_editor_utility_pane_integration
    PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>"
)

duct_add_gtest(duct_test_editor_workspace
    SOURCES
        test_editor_workspace_state.cpp
        test_editor_workspace_accepted_state.cpp
        test_editor_workspace_layout_ops.cpp
        test_editor_scene_workspace_layout_defaults.cpp
        test_editor_scene_workspace_policy.cpp
        test_editor_workspace_geometry.cpp
        test_editor_workspace_session.cpp
        test_editor_workspace_docking.cpp
        test_editor_workspace_floating.cpp
        editor_workspace_session_fixture.cpp
        test_editor_workspace_codec.cpp
        test_editor_workspace_composition.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_app_services
    SOURCES
        test_editor_scene_file_io.cpp
        test_editor_interactive_resize_controller.cpp
        test_editor_memory_sampling.cpp
        test_editor_workspace_product_path.cpp
        test_editor_product_style_sheet.cpp
        test_editor_scene_viewport_integration.cpp
        test_editor_output_log_store.cpp
        test_editor_pane_registry.cpp
        test_editor_scene_pane_providers.cpp
        test_project_manager_finalized_action_queue.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_project_session
    SOURCES test_editor_project_session.cpp
    LIBS
        duct_core
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_editor_profiler
    SOURCES test_editor_profiler_model.cpp
    LIBS duct_editor_app duct_core
    LABELS "unit;editor_app"
)
