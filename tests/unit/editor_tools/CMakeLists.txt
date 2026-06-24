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

duct_add_gtest(duct_test_gizmo_matrix_adapter
    SOURCES test_gizmo_matrix_adapter.cpp
    LIBS
        duct_core
        duct_editor_widgets
    LABELS unit
)

# compile-boundary test: must NOT link duct_editor_widgets directly with
# ImGuizmo headers — the compile-boundary is enforced by the fact that
# editor_gizmo.h does not expose ImGuizmo types.
# We link duct_editor_tools (which transitively links duct_editor_widgets)
# to ensure the public API compiles without ImGuizmo.h in this TU.
duct_add_gtest(duct_test_imguizmo_compile_boundary
    SOURCES test_imguizmo_compile_boundary.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_editor_framework
        duct_editor_documents
        duct_editor_tools
    LABELS unit
)
