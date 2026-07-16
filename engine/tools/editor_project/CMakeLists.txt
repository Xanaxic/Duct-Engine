add_library(duct_editor_project STATIC
    project_index.h
    project_index.cpp
    project_template.h
    project_template_transaction_internal.h
    project_template.cpp
)

target_include_directories(duct_editor_project PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_project PUBLIC cxx_std_20)

target_link_libraries(duct_editor_project
    PUBLIC  duct_core
            duct_scene
            duct_serialization
    PRIVATE duct_ecs
)

duct_set_target_warnings(duct_editor_project)
duct_target_precompiled_headers(duct_editor_project)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    project_index.h
    project_index.cpp
    project_template.h
    project_template_transaction_internal.h
    project_template.cpp
)
