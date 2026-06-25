find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_viewport_panel
    SOURCES test_viewport_panel.cpp
    LIBS
        duct_core
        duct_editor_framework
        imgui::imgui
    LABELS unit
)

duct_add_gtest(duct_test_editor_shell
    SOURCES test_editor_shell.cpp
    LIBS
        duct_core
        duct_editor_framework
        imgui::imgui
    LABELS unit
)

duct_add_gtest(duct_test_editor_reflection_context
    SOURCES test_editor_reflection_context.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_reflected_property_writeback
    SOURCES test_reflected_property_writeback.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_edit_context
    SOURCES test_edit_context.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_editor_command_stack
    SOURCES test_editor_command_stack.cpp
    LIBS
        duct_core
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_editor_document_registry
    SOURCES test_editor_document_registry.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_editor_input_system
    SOURCES test_editor_input_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_platform
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_editor_viewport
    SOURCES test_editor_viewport.cpp
    LIBS
        duct_core
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_viewport_nav_integration
    SOURCES test_viewport_nav_integration.cpp
    LIBS
        duct_core
        duct_platform
        duct_editor_framework
    LABELS unit
)
