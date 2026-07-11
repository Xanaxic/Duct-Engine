# duct_test_editor_tools — unit tests for editor tool contracts,
# SetTransformCommand, EditorTransaction, and compile boundaries.

duct_add_gtest(duct_test_transform_utils
    SOURCES test_transform_utils.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_set_transform_command
    SOURCES test_set_transform_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_editor_transaction
    SOURCES test_editor_transaction.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_editor_tool_manager
    SOURCES test_editor_tool_manager.cpp
    LIBS
        duct_core
        duct_editor_framework
        duct_editor_tools
    LABELS unit
)
