duct_add_gtest(duct_test_set_trivial_reflected_property_command
    SOURCES test_set_trivial_reflected_property_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_create_entity_command
    SOURCES test_create_entity_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_rename_entity_command
    SOURCES test_rename_entity_command.cpp
    LIBS duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_create_mesh_entity_command
    SOURCES test_create_mesh_entity_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_delete_entity_command
    SOURCES test_delete_entity_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_scene_group_commands
    SOURCES test_scene_group_commands.cpp
    LIBS duct_editor_documents
    LABELS unit
)

duct_add_gtest(duct_test_reparent_entity_command
    SOURCES test_reparent_entity_command.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_documents
    LABELS unit
)
