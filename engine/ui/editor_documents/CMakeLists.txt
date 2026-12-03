add_library(duct_editor_documents STATIC
    create_entity_command.h
    create_entity_command.cpp
    create_mesh_entity_command.h
    create_mesh_entity_command.cpp
    delete_entity_command.h
    delete_entity_command.cpp
    instantiate_subtree_command.h
    instantiate_subtree_command.cpp
    rename_entity_command.h
    rename_entity_command.cpp
    reparent_entity_command.h
    reparent_entity_command.cpp
    scene_command_context.h
    scene_command_support_internal.h
    scene_command_support_internal.cpp
    scene_entity_selection.h
    scene_entity_selection.cpp
    scene_group_commands.h
    scene_group_commands.cpp
    set_trivial_reflected_property_command.h
    set_trivial_reflected_property_command.cpp
    set_transform_command.h
    set_transform_command.cpp
)

target_include_directories(duct_editor_documents PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_documents PUBLIC cxx_std_20)

target_link_libraries(duct_editor_documents
    PUBLIC  duct_editor_framework
            duct_scene
            duct_ecs
            duct_core
)

duct_set_target_warnings(duct_editor_documents)
duct_target_precompiled_headers(duct_editor_documents)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    create_entity_command.h
    create_entity_command.cpp
    create_mesh_entity_command.h
    create_mesh_entity_command.cpp
    delete_entity_command.h
    delete_entity_command.cpp
    instantiate_subtree_command.h
    instantiate_subtree_command.cpp
    rename_entity_command.h
    rename_entity_command.cpp
    reparent_entity_command.h
    reparent_entity_command.cpp
    scene_command_context.h
    scene_command_support_internal.h
    scene_command_support_internal.cpp
    scene_entity_selection.h
    scene_entity_selection.cpp
    scene_group_commands.h
    scene_group_commands.cpp
    set_trivial_reflected_property_command.h
    set_trivial_reflected_property_command.cpp
    set_transform_command.h
    set_transform_command.cpp
)
