duct_add_gtest(duct_test_mesh_import
    SOURCES test_mesh_import.cpp
    LIBS
    duct_asset_importer_core
    LABELS "integration;tools"
)

duct_add_gtest(duct_test_asset_importer_cli
    SOURCES test_asset_importer_cli.cpp
    LIBS
    duct_texture_codec
    duct_asset_importer_core
    duct_gpu_upload
    LABELS "integration;tools"
    PROPERTIES
    ENVIRONMENT "DUCT_TEST_IMPORTER_EXE=$<TARGET_FILE:duct_asset_importer>"
)

add_dependencies(duct_test_asset_importer_cli duct_asset_importer)

duct_add_gtest(duct_test_importer_textured_material
    SOURCES test_importer_textured_material.cpp test_texture_mips.cpp test_texture_encoding.cpp
    LIBS
    duct_asset_importer_core
    duct_gpu_upload
    duct_texture_codec
    LABELS "integration;tools"
    PROPERTIES
    ENVIRONMENT "DUCT_TEST_IMPORTER_EXE=$<TARGET_FILE:duct_asset_importer>"
)

add_dependencies(duct_test_importer_textured_material duct_asset_importer)

duct_add_gtest(duct_test_importer_manifest
    SOURCES test_importer_manifest.cpp
    LIBS
    duct_asset_importer_core
    duct_asset_manifest_io
    duct_gpu_upload
    LABELS "integration;tools"
    PROPERTIES
    ENVIRONMENT "DUCT_TEST_IMPORTER_EXE=$<TARGET_FILE:duct_asset_importer>"
)

add_dependencies(duct_test_importer_manifest duct_asset_importer)

duct_add_gtest(duct_test_manifest_e2e_load
    SOURCES test_manifest_e2e_load.cpp
    LIBS
    duct_asset_importer_core
    duct_asset_manifest_io
    duct_gpu_upload
    LABELS "integration;tools"
    PROPERTIES
    ENVIRONMENT "DUCT_TEST_IMPORTER_EXE=$<TARGET_FILE:duct_asset_importer>"
)

add_dependencies(duct_test_manifest_e2e_load duct_asset_importer)
