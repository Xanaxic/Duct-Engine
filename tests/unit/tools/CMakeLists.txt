add_executable(duct_test_asset_manifest_json
    test_asset_manifest_json.cpp
)

target_link_libraries(duct_test_asset_manifest_json PRIVATE
    duct_asset_manifest_io
)

duct_set_target_warnings(duct_test_asset_manifest_json)

add_test(NAME duct_test_asset_manifest_json COMMAND duct_test_asset_manifest_json)
set_tests_properties(duct_test_asset_manifest_json PROPERTIES LABELS "unit;persistence;asset-identity")

add_executable(duct_test_asset_database
    test_asset_database.cpp
)

target_link_libraries(duct_test_asset_database PRIVATE
    duct_asset_database
    duct_test_shared
)

duct_set_target_warnings(duct_test_asset_database)

add_test(NAME duct_test_asset_database COMMAND duct_test_asset_database)
set_tests_properties(duct_test_asset_database PROPERTIES LABELS "unit;persistence;asset-identity")

add_executable(duct_test_import_manifest_build
    test_import_manifest_build.cpp
)

target_link_libraries(duct_test_import_manifest_build PRIVATE
    duct_asset_importer_core
)

duct_set_target_warnings(duct_test_import_manifest_build)

add_test(NAME duct_test_import_manifest_build COMMAND duct_test_import_manifest_build)
set_tests_properties(duct_test_import_manifest_build PROPERTIES LABELS "unit;persistence;asset-identity")

add_executable(duct_test_mesh_import_core
    test_mesh_import_core.cpp
)

target_link_libraries(duct_test_mesh_import_core PRIVATE
    duct_asset_importer_core
)

duct_set_target_warnings(duct_test_mesh_import_core)
duct_copy_runtime_dlls(duct_test_mesh_import_core)

add_test(NAME duct_test_mesh_import_core COMMAND duct_test_mesh_import_core)
set_tests_properties(duct_test_mesh_import_core PROPERTIES LABELS unit)

add_executable(duct_test_manifest_load_and_mount
    test_manifest_load_and_mount.cpp
)

target_link_libraries(duct_test_manifest_load_and_mount PRIVATE
    duct_asset_manifest_io
    duct_test_shared
)

duct_set_target_warnings(duct_test_manifest_load_and_mount)

add_test(NAME duct_test_manifest_load_and_mount COMMAND duct_test_manifest_load_and_mount)
set_tests_properties(duct_test_manifest_load_and_mount PROPERTIES LABELS "unit;persistence;asset-identity")
