add_executable(duct_test_mesh_import_assimp
    test_mesh_import_assimp.cpp
)

target_link_libraries(duct_test_mesh_import_assimp PRIVATE
    duct_asset_importer_core
)

duct_set_target_warnings(duct_test_mesh_import_assimp)

add_test(NAME duct_test_mesh_import_assimp COMMAND duct_test_mesh_import_assimp)
set_tests_properties(duct_test_mesh_import_assimp PROPERTIES LABELS "integration;tools")

add_executable(duct_test_asset_importer_cli
    test_asset_importer_cli.cpp
)

target_link_libraries(duct_test_asset_importer_cli PRIVATE
    duct_asset_importer_core
    duct_gpu_upload
)

add_dependencies(duct_test_asset_importer_cli duct_asset_importer)

duct_set_target_warnings(duct_test_asset_importer_cli)

add_test(NAME duct_test_asset_importer_cli
    COMMAND duct_test_asset_importer_cli $<TARGET_FILE:duct_asset_importer>
)
set_tests_properties(duct_test_asset_importer_cli PROPERTIES LABELS "integration;tools")
