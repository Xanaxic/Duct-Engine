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
add_custom_target(duct_test_mesh
    DEPENDS duct_test_mesh_resource
)
duct_add_runtime_test(duct_test_mesh_resource duct_test_mesh)
set_tests_properties(duct_test_mesh PROPERTIES
    LABELS "unit;resource;mesh"
)

duct_add_gtest(duct_test_material_resource
    SOURCES test_material_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
)

duct_add_gtest(duct_test_material_golden
    SOURCES test_material_golden.cpp
    LIBS duct_resource
    LABELS "unit;resource;material"
)
duct_add_runtime_test(duct_test_material_golden duct_test_material_golden)
set_tests_properties(duct_test_material_golden PROPERTIES
    LABELS "unit;resource;material"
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
    SOURCES test_environment_resource.cpp test_reflection_probe_resource.cpp test_irradiance_volume_resource.cpp test_lightmap_resource.cpp
    LIBS duct_resource
    LABELS "unit;resource"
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

add_custom_target(duct_test_resource
    DEPENDS
        duct_test_resource_handle
        duct_test_resource_registry
        duct_test_raw_data_resource
        duct_test_mesh_resource
        duct_test_material_resource
        duct_test_material_resource_format
        duct_test_material_golden
        duct_test_resource_ref
        duct_test_asset_manifest
        duct_test_asset_registry
        duct_test_resource_ref_resolve
        duct_test_texture_resource
        duct_test_texture_resource_format
        duct_test_environment_resource
        duct_test_ductmesh_load
        duct_test_asset_manifest_mount
        duct_test_resource_load_request
        duct_test_resource_load_queue
        duct_test_load_plan
)

target_compile_definitions(duct_test_environment_resource PRIVATE
    DUCT_REFLECTION_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/reflection_probes"
)
