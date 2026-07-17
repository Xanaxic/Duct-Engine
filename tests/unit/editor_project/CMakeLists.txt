duct_add_gtest(duct_test_editor_project
    SOURCES
        test_editor_project.cpp
        test_project_index.cpp
    LIBS
        duct_core
        duct_scene
        duct_serialization
        duct_editor_framework
        duct_editor_project
    LABELS unit
)

target_compile_definitions(duct_test_editor_project PRIVATE
    DUCT_PROJECT_COMPAT_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/project_compat/v1"
)
