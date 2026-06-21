duct_add_gtest(duct_test_resource_handle
    SOURCES test_resource_handle.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_resource_registry
    SOURCES test_resource_registry.cpp
    LIBS duct_resource
    LABELS "unit;resource;concurrency"
)

duct_add_gtest(duct_test_raw_data_resource
    SOURCES test_raw_data_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_mesh_resource
    SOURCES test_mesh_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_material_resource
    SOURCES test_material_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_resource_ref
    SOURCES test_resource_ref.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_asset_manifest
    SOURCES test_asset_manifest.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_asset_registry
    SOURCES test_asset_registry.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_resource_ref_resolve
    SOURCES test_resource_ref_resolve.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_texture_resource
    SOURCES test_texture_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_texture_resource_format
    SOURCES test_texture_resource_format.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_environment_resource
    SOURCES test_environment_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)
target_compile_definitions(duct_test_environment_resource PRIVATE
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)

duct_add_gtest(duct_test_material_resource_format
    SOURCES test_material_resource_format.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_ductmesh_load
    SOURCES test_ductmesh_load.cpp
    LIBS
    duct_resource
    duct_gpu_upload
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_asset_manifest_mount
    SOURCES test_asset_manifest_mount.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_resource_load_request
    SOURCES test_resource_load_request.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_resource_load_queue
    SOURCES test_resource_load_queue.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_load_plan
    SOURCES test_load_plan.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)
