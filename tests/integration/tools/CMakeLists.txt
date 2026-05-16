add_executable(duct_test_mesh_import_assimp
    test_mesh_import_assimp.cpp
)

target_link_libraries(duct_test_mesh_import_assimp PRIVATE
    duct_asset_importer_core
)

duct_set_target_warnings(duct_test_mesh_import_assimp)
duct_copy_runtime_dlls(duct_test_mesh_import_assimp)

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
duct_copy_runtime_dlls(duct_test_asset_importer_cli)

add_test(NAME duct_test_asset_importer_cli
    COMMAND duct_test_asset_importer_cli $<TARGET_FILE:duct_asset_importer>
)
set_tests_properties(duct_test_asset_importer_cli PROPERTIES LABELS "integration;tools")

add_test(NAME duct_test_asset_importer_launch
    COMMAND $<TARGET_FILE:duct_asset_importer> --help
)
set_tests_properties(duct_test_asset_importer_launch PROPERTIES LABELS "integration;tools;smoke")

add_executable(duct_test_importer_textured_material
    test_importer_textured_material.cpp
)

target_link_libraries(duct_test_importer_textured_material PRIVATE
    duct_asset_importer_core
    duct_gpu_upload
)

add_dependencies(duct_test_importer_textured_material duct_asset_importer)

duct_set_target_warnings(duct_test_importer_textured_material)
duct_copy_runtime_dlls(duct_test_importer_textured_material)

add_test(NAME duct_test_importer_textured_material
    COMMAND duct_test_importer_textured_material $<TARGET_FILE:duct_asset_importer>
)
set_tests_properties(duct_test_importer_textured_material PROPERTIES LABELS "integration;tools")

add_executable(duct_test_importer_manifest
    test_importer_manifest.cpp
)

target_link_libraries(duct_test_importer_manifest PRIVATE
    duct_asset_importer_core
    duct_asset_manifest_io
    duct_gpu_upload
    duct_test_shared
)

add_dependencies(duct_test_importer_manifest duct_asset_importer)

duct_set_target_warnings(duct_test_importer_manifest)
duct_copy_runtime_dlls(duct_test_importer_manifest)

add_test(NAME duct_test_importer_manifest
    COMMAND duct_test_importer_manifest $<TARGET_FILE:duct_asset_importer>
)
set_tests_properties(duct_test_importer_manifest PROPERTIES LABELS "integration;tools")

add_executable(duct_test_manifest_e2e_load
    test_manifest_e2e_load.cpp
)

target_link_libraries(duct_test_manifest_e2e_load PRIVATE
    duct_asset_importer_core
    duct_asset_manifest_io
    duct_gpu_upload
    duct_test_shared
)

add_dependencies(duct_test_manifest_e2e_load duct_asset_importer)

duct_set_target_warnings(duct_test_manifest_e2e_load)
duct_copy_runtime_dlls(duct_test_manifest_e2e_load)

add_test(NAME duct_test_manifest_e2e_load
    COMMAND duct_test_manifest_e2e_load $<TARGET_FILE:duct_asset_importer>
)
set_tests_properties(duct_test_manifest_e2e_load PROPERTIES LABELS "integration;tools")
