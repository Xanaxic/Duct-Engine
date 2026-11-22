duct_add_gtest(duct_test_asset_manifest_json
    SOURCES test_asset_manifest_json.cpp
    LIBS duct_asset_manifest_io
    LABELS "unit;tools;persistence;asset-identity"
)

duct_add_gtest(duct_test_asset_database
    SOURCES test_asset_database.cpp test_project_asset_catalog.cpp test_project_asset_write_session.cpp test_lighting_bake_package.cpp
    LIBS duct_asset_database
    LABELS "unit;tools;persistence;asset-identity"
)

duct_add_gtest(duct_test_import_manifest_build
    SOURCES test_import_manifest_build.cpp test_project_asset_import.cpp
    LIBS duct_asset_importer_core
    LABELS "unit;tools;persistence;asset-identity"
)

duct_add_gtest(duct_test_mesh_import_core
    SOURCES test_mesh_import_core.cpp
    LIBS duct_asset_importer_core
    LABELS "unit;tools"
)

duct_add_gtest(duct_test_manifest_load_and_mount
    SOURCES test_manifest_load_and_mount.cpp
    LIBS duct_asset_manifest_io
    LABELS "unit;tools;persistence;asset-identity"
)
