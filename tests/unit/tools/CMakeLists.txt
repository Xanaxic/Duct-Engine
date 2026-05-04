add_executable(duct_test_mesh_import_core
    test_mesh_import_core.cpp
)

target_link_libraries(duct_test_mesh_import_core PRIVATE
    duct_asset_importer_core
)

duct_set_target_warnings(duct_test_mesh_import_core)

add_test(NAME duct_test_mesh_import_core COMMAND duct_test_mesh_import_core)
set_tests_properties(duct_test_mesh_import_core PROPERTIES LABELS unit)
