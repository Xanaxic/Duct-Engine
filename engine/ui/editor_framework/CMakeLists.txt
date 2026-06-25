find_package(imgui CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(duct_editor_framework STATIC
    editor_framework.h
    editor_framework.cpp
    viewport_panel.h
    viewport_panel.cpp
    editor_reflection_context.h
    editor_reflection_context.cpp
    reflected_property_writeback.h
    reflected_property_writeback.cpp
    edit_context.h
    editor_document_types.h
    editor_document_id.h
    editor_document.h
    editor_document_registry.h
    editor_document_registry.cpp
    editor_project_session.h
    editor_command_context.h
    editor_texture_id.h
    editor_command.h
    editor_command_stack.h
    editor_command_stack.cpp
    editor_services.h
    editor_shell.h
    editor_shell.cpp
    editor_panel_registry.h
    editor_panel_registry.cpp
    editor_command_registry.h
    editor_command_registry.cpp
    editor_menu_registry.h
    editor_menu_registry.cpp
    editor_layout_manager.h
    editor_layout_manager.cpp
    editor_input_chord.h
    editor_input_chord.cpp
    editor_action_registry.h
    editor_action_registry.cpp
    editor_binding_registry.h
    editor_binding_registry.cpp
    editor_input_system.h
    editor_input_system.cpp
    editor_builtin_actions.h
    editor_builtin_actions.cpp
    editor_viewport_camera_tuning.h
    editor_viewport_camera_tuning.cpp
    editor_settings.h
    editor_settings.cpp
    editor_debug_draw_list.h
    editor_debug_draw_list.cpp
    viewport_navigation_tool.h
    viewport_navigation_tool.cpp
    editor_transaction.h
    editor_transaction.cpp
)

target_include_directories(duct_editor_framework PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_framework PUBLIC cxx_std_20)

target_link_libraries(duct_editor_framework
    PUBLIC  duct_editor_ui
            duct_ecs
            duct_core
            duct_scene
            duct_platform
    PRIVATE
            imgui::imgui
            duct_camera
            duct_serialization
            duct_resource
            nlohmann_json::nlohmann_json
)

duct_set_target_warnings(duct_editor_framework)
duct_target_precompiled_headers(duct_editor_framework)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_framework.h
    editor_framework.cpp
    viewport_panel.h
    viewport_panel.cpp
    editor_reflection_context.h
    editor_reflection_context.cpp
    reflected_property_writeback.h
    reflected_property_writeback.cpp
    edit_context.h
    editor_document_types.h
    editor_document_id.h
    editor_document.h
    editor_document_registry.h
    editor_document_registry.cpp
    editor_project_session.h
    editor_command_context.h
    editor_texture_id.h
    editor_command.h
    editor_command_stack.h
    editor_command_stack.cpp
    editor_services.h
    editor_shell.h
    editor_shell.cpp
    editor_panel_registry.h
    editor_panel_registry.cpp
    editor_command_registry.h
    editor_command_registry.cpp
    editor_menu_registry.h
    editor_menu_registry.cpp
    editor_layout_manager.h
    editor_layout_manager.cpp
    editor_input_chord.h
    editor_input_chord.cpp
    editor_action_registry.h
    editor_action_registry.cpp
    editor_binding_registry.h
    editor_binding_registry.cpp
    editor_input_system.h
    editor_input_system.cpp
    editor_builtin_actions.h
    editor_builtin_actions.cpp
    editor_viewport_camera_tuning.h
    editor_viewport_camera_tuning.cpp
    editor_settings.h
    editor_settings.cpp
    editor_debug_draw_list.h
    editor_debug_draw_list.cpp
    viewport_navigation_tool.h
    viewport_navigation_tool.cpp
    editor_transaction.h
    editor_transaction.cpp
)
