duct_add_gtest(duct_tests
    SOURCES test_smoke.cpp
    LIBS
    duct_core
    duct_platform
    duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_result
    SOURCES test_result.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_time
    SOURCES test_time.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_simulation_step
    SOURCES test_simulation_step.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_assert
    SOURCES test_assert.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_log
    SOURCES test_log.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_log_failure_model
    SOURCES test_log_failure_model.cpp
    LIBS
    duct_core
    LABELS "unit;core;concurrency"
)

duct_add_gtest(duct_test_allocator
    SOURCES test_allocator.cpp
    LIBS
    duct_core
    LABELS "unit;memory-safety"
)

duct_add_gtest(duct_test_allocator_overflow
    SOURCES test_allocator_overflow.cpp
    LIBS
    duct_core
    LABELS "unit;memory-safety"
)

duct_add_gtest(duct_test_allocator_report
    SOURCES test_allocator_report.cpp
    LIBS
    duct_core
    LABELS "unit;core;memory-safety"
)

duct_add_gtest(duct_test_memory_allocator_adapter
    SOURCES test_memory_allocator_adapter.cpp
    LIBS
    duct_core
    LABELS "unit;core;memory-safety"
)

duct_add_gtest(duct_test_scratch_allocator
    SOURCES test_scratch_allocator.cpp
    LIBS
    duct_core
    LABELS "unit;core;memory-safety"
)

duct_add_gtest(duct_test_cvar
    SOURCES test_cvar_simple.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_cvar_snapshot
    SOURCES test_cvar_snapshot.cpp
    LIBS
    duct_core
    LABELS "unit;core;concurrency"
)

duct_add_gtest(duct_test_vfs
    SOURCES test_vfs.cpp
    LIBS
    duct_core
    LABELS "unit;core;concurrency"
)

duct_add_gtest(duct_test_vfs_read_errors
    SOURCES test_vfs_read_errors.cpp
    LIBS
    duct_core
    LABELS "unit;core;concurrency"
)

duct_add_gtest(duct_test_type_registry
    SOURCES test_type_registry.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_reflection_property_access
    SOURCES test_reflection_property_access.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_profiler
    SOURCES test_profiler.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_engine_config
    SOURCES test_engine_config.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_project_id
    SOURCES test_project_id.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_project_config
    SOURCES test_project_config.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

target_compile_definitions(duct_test_project_config PRIVATE
    DUCT_PROJECT_COMPAT_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/project_compat/v1"
)

duct_add_gtest(duct_test_path_codec
    SOURCES test_path_codec.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_atomic_directory
    SOURCES test_atomic_directory.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)

duct_add_gtest(duct_test_entity_handle
    SOURCES test_entity_handle.cpp
    LIBS
    duct_core
    LABELS unit
)

duct_add_gtest(duct_test_generational_pool
    SOURCES test_generational_pool.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)
target_compile_definitions(duct_test_generational_pool PRIVATE
    DUCT_CORE_GENERATIONAL_POOL_TEST_ACCESS
)

duct_add_gtest(duct_test_asset_id
    SOURCES test_asset_id.cpp
    LIBS
    duct_core
    LABELS "unit;asset-identity"
)

duct_add_gtest(duct_test_sha256
    SOURCES test_sha256.cpp
    LIBS
    duct_core
    LABELS "unit;asset-identity"
)

duct_add_gtest(duct_test_string_id
    SOURCES test_string_id.cpp
    LIBS
    duct_core
    LABELS "unit;core;concurrency"
)
