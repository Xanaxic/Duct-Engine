duct_add_gtest(duct_test_viewport_panel
    SOURCES test_viewport_panel.cpp
    LIBS
        duct_core
        duct_editor_framework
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
        duct_ecs
        duct_scene
        duct_editor_framework
    LABELS unit
)

duct_add_gtest(duct_test_set_trivial_reflected_property_command
    SOURCES test_set_trivial_reflected_property_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
    LABELS unit
)
