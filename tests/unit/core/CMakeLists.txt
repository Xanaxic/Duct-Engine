add_executable(duct_tests
    test_smoke.cpp
)

target_link_libraries(duct_tests PRIVATE
    duct_core
    duct_platform
    duct_rhi
)

duct_set_target_warnings(duct_tests)

add_test(NAME duct_tests_smoke COMMAND duct_tests)
set_tests_properties(duct_tests_smoke PROPERTIES LABELS unit)

add_executable(duct_test_result
    test_result.cpp
)

target_link_libraries(duct_test_result PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_result)

add_test(NAME duct_test_result COMMAND duct_test_result)
set_tests_properties(duct_test_result PROPERTIES LABELS unit)

add_executable(duct_test_assert
    test_assert.cpp
)

target_link_libraries(duct_test_assert PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_assert)

add_test(NAME duct_test_assert COMMAND duct_test_assert)
set_tests_properties(duct_test_assert PROPERTIES LABELS unit)

add_executable(duct_test_log
    test_log.cpp
)

target_link_libraries(duct_test_log PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_log)

add_test(NAME duct_test_log COMMAND duct_test_log)
set_tests_properties(duct_test_log PROPERTIES LABELS unit)

add_executable(duct_test_allocator
    test_allocator.cpp
)

target_link_libraries(duct_test_allocator PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_allocator)

add_test(NAME duct_test_allocator COMMAND duct_test_allocator)
set_tests_properties(duct_test_allocator PROPERTIES LABELS "unit;memory-safety")

add_executable(duct_test_allocator_overflow
    test_allocator_overflow.cpp
)

target_link_libraries(duct_test_allocator_overflow PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_allocator_overflow)

add_test(NAME duct_test_allocator_overflow COMMAND duct_test_allocator_overflow)
set_tests_properties(duct_test_allocator_overflow PROPERTIES LABELS "unit;memory-safety")

add_executable(duct_test_cvar
    test_cvar_simple.cpp
)

target_link_libraries(duct_test_cvar PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_cvar)

add_test(NAME duct_test_cvar COMMAND duct_test_cvar)
set_tests_properties(duct_test_cvar PROPERTIES LABELS unit)

add_executable(duct_test_vfs
    test_vfs.cpp
)

target_link_libraries(duct_test_vfs PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_vfs)

add_test(NAME duct_test_vfs COMMAND duct_test_vfs)
set_tests_properties(duct_test_vfs PROPERTIES LABELS unit)

add_executable(duct_test_type_registry
    test_type_registry.cpp
)

target_link_libraries(duct_test_type_registry PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_type_registry)

add_test(NAME duct_test_type_registry COMMAND duct_test_type_registry)
set_tests_properties(duct_test_type_registry PROPERTIES LABELS unit)

add_executable(duct_test_profiler
    test_profiler.cpp
)

target_link_libraries(duct_test_profiler PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_profiler)

add_test(NAME duct_test_profiler COMMAND duct_test_profiler)
set_tests_properties(duct_test_profiler PROPERTIES LABELS unit)

add_executable(duct_test_engine_config
    test_engine_config.cpp
)

target_link_libraries(duct_test_engine_config PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_engine_config)

add_test(NAME duct_test_engine_config COMMAND duct_test_engine_config)
set_tests_properties(duct_test_engine_config PROPERTIES LABELS unit)

add_executable(duct_test_entity_handle
    test_entity_handle.cpp
)

target_link_libraries(duct_test_entity_handle PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_entity_handle)

add_test(NAME duct_test_entity_handle COMMAND duct_test_entity_handle)
set_tests_properties(duct_test_entity_handle PROPERTIES LABELS unit)

add_executable(duct_test_asset_id
    test_asset_id.cpp
)

target_link_libraries(duct_test_asset_id PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_asset_id)

add_test(NAME duct_test_asset_id COMMAND duct_test_asset_id)
set_tests_properties(duct_test_asset_id PROPERTIES LABELS "unit;asset-identity")

add_executable(duct_test_sha256
    test_sha256.cpp
)

target_link_libraries(duct_test_sha256 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_sha256)

add_test(NAME duct_test_sha256 COMMAND duct_test_sha256)
set_tests_properties(duct_test_sha256 PROPERTIES LABELS "unit;asset-identity")
