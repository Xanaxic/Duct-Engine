add_executable(duct_test_resource_handle
    test_resource_handle.cpp
)

target_link_libraries(duct_test_resource_handle PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_handle)

add_test(NAME duct_test_resource_handle COMMAND duct_test_resource_handle)
set_tests_properties(duct_test_resource_handle PROPERTIES LABELS unit)

add_executable(duct_test_resource_registry
    test_resource_registry.cpp
)

target_link_libraries(duct_test_resource_registry PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_registry)

add_test(NAME duct_test_resource_registry COMMAND duct_test_resource_registry)
set_tests_properties(duct_test_resource_registry PROPERTIES LABELS unit)

add_executable(duct_test_raw_data_resource
    test_raw_data_resource.cpp
)

target_link_libraries(duct_test_raw_data_resource PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_raw_data_resource)

add_test(NAME duct_test_raw_data_resource COMMAND duct_test_raw_data_resource)
set_tests_properties(duct_test_raw_data_resource PROPERTIES LABELS unit)

add_executable(duct_test_mesh_resource
    test_mesh_resource.cpp
)

target_link_libraries(duct_test_mesh_resource PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_mesh_resource)

add_test(NAME duct_test_mesh_resource COMMAND duct_test_mesh_resource)
set_tests_properties(duct_test_mesh_resource PROPERTIES LABELS unit)

add_executable(duct_test_material_resource
    test_material_resource.cpp
)

target_link_libraries(duct_test_material_resource PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_material_resource)

add_test(NAME duct_test_material_resource COMMAND duct_test_material_resource)
set_tests_properties(duct_test_material_resource PROPERTIES LABELS unit)

add_executable(duct_test_resource_ref
    test_resource_ref.cpp
)

target_link_libraries(duct_test_resource_ref PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_ref)

add_test(NAME duct_test_resource_ref COMMAND duct_test_resource_ref)
set_tests_properties(duct_test_resource_ref PROPERTIES LABELS unit)

add_executable(duct_test_asset_manifest
    test_asset_manifest.cpp
)

target_link_libraries(duct_test_asset_manifest PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_asset_manifest)

add_test(NAME duct_test_asset_manifest COMMAND duct_test_asset_manifest)
set_tests_properties(duct_test_asset_manifest PROPERTIES LABELS unit)

add_executable(duct_test_asset_registry
    test_asset_registry.cpp
)

target_link_libraries(duct_test_asset_registry PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_asset_registry)

add_test(NAME duct_test_asset_registry COMMAND duct_test_asset_registry)
set_tests_properties(duct_test_asset_registry PROPERTIES LABELS unit)

add_executable(duct_test_resource_ref_resolve
    test_resource_ref_resolve.cpp
)

target_link_libraries(duct_test_resource_ref_resolve PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_ref_resolve)

add_test(NAME duct_test_resource_ref_resolve COMMAND duct_test_resource_ref_resolve)
set_tests_properties(duct_test_resource_ref_resolve PROPERTIES LABELS unit)

add_executable(duct_test_texture_resource
    test_texture_resource.cpp
)

target_link_libraries(duct_test_texture_resource PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_texture_resource)

add_test(NAME duct_test_texture_resource COMMAND duct_test_texture_resource)
set_tests_properties(duct_test_texture_resource PROPERTIES LABELS unit)

add_executable(duct_test_texture_resource_format
    test_texture_resource_format.cpp
)

target_link_libraries(duct_test_texture_resource_format PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_texture_resource_format)

add_test(NAME duct_test_texture_resource_format COMMAND duct_test_texture_resource_format)
set_tests_properties(duct_test_texture_resource_format PROPERTIES LABELS unit)

add_executable(duct_test_material_resource_format
    test_material_resource_format.cpp
)

target_link_libraries(duct_test_material_resource_format PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_material_resource_format)

add_test(NAME duct_test_material_resource_format COMMAND duct_test_material_resource_format)
set_tests_properties(duct_test_material_resource_format PROPERTIES LABELS unit)

add_executable(duct_test_ductmesh_load
    test_ductmesh_load.cpp
)

target_link_libraries(duct_test_ductmesh_load PRIVATE
    duct_resource
    duct_gpu_upload
)

duct_set_target_warnings(duct_test_ductmesh_load)

add_test(NAME duct_test_ductmesh_load COMMAND duct_test_ductmesh_load)
set_tests_properties(duct_test_ductmesh_load PROPERTIES LABELS unit)

add_executable(duct_test_asset_manifest_mount
    test_asset_manifest_mount.cpp
)

target_link_libraries(duct_test_asset_manifest_mount PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_asset_manifest_mount)

add_test(NAME duct_test_asset_manifest_mount COMMAND duct_test_asset_manifest_mount)
set_tests_properties(duct_test_asset_manifest_mount PROPERTIES LABELS unit)

add_executable(duct_test_resource_load_request
    test_resource_load_request.cpp
)

target_link_libraries(duct_test_resource_load_request PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_load_request)

add_test(NAME duct_test_resource_load_request COMMAND duct_test_resource_load_request)
set_tests_properties(duct_test_resource_load_request PROPERTIES LABELS unit)

add_executable(duct_test_resource_load_queue
    test_resource_load_queue.cpp
)

target_link_libraries(duct_test_resource_load_queue PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_load_queue)

add_test(NAME duct_test_resource_load_queue COMMAND duct_test_resource_load_queue)
set_tests_properties(duct_test_resource_load_queue PROPERTIES LABELS unit)

add_executable(duct_test_load_plan
    test_load_plan.cpp
)

target_link_libraries(duct_test_load_plan PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_load_plan)

add_test(NAME duct_test_load_plan COMMAND duct_test_load_plan)
set_tests_properties(duct_test_load_plan PROPERTIES LABELS unit)
