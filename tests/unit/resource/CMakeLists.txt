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
