add_library(duct_core STATIC
    identity/asset_id.h
    identity/artifact_id.h
    identity/typed_guid.h
    core.cpp
    core.h
    identity/entity_handle.h
    identity/scene_entity_id.h
    error/assert.h
    error/error.cpp
    error/error_code.h
    error/result.h
    identity/guid.cpp
    identity/guid.h
    hash/sha256.cpp
    hash/sha256.h
    hash/stable_type_hash.h
    math/angle.h
    math/bvh.h
    math/color.h
    math/constants.h
    math/culling.h
    math/curves.h
    math/double2.h
    math/double3.h
    math/double4.h
    math/dual_quat.h
    math/elementary.h
    math/epsilon.h
    math/fast_math.h
    math/geometry.h
    math/geometry_primitives.h
    math/int2.h
    math/int3.h
    math/int4.h
    math/intersections.h
    math/large_world.h
    math/mat3.h
    math/mat4.h
    math/math.h
    math/math_utils.h
    math/noise.h
    math/packing.h
    math/picking.h
    math/projection.h
    math/quat.h
    math/random.h
    math/rect.h
    math/sampling.h
    math/simd.h
    math/simd_math.h
    math/simd_math.cpp
    math/spatial_code.h
    math/swizzle.h
    math/transform.h
    math/vec2.h
    math/vec3.h
    math/vec4.h
    memory/allocation_desc.h
    memory/allocation_report.h
    memory/allocator.h
    memory/checked_math.h
    memory/default_allocator.h
    memory/default_allocator.cpp
    memory/pool_allocator.h
    memory/pool_allocator.cpp
    memory/scratch_allocator.h
    memory/scratch_allocator.cpp
    memory/linear_allocator.h
    memory/linear_allocator.cpp
    memory/memory.h
    memory/memory.cpp
    log/log.cpp
    log/log.h
    log/log_sinks.cpp
    log/log_sinks.h
    config/cvar.h
    config/cvar.cpp
    config/engine_config.h
    config/engine_config.cpp
    profiler/profiler.h
    profiler/profiler.cpp
    io/vfs.h
    io/vfs.cpp
    reflection/type_registry.h
    reflection/type_registry.cpp
)

target_include_directories(duct_core PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_core PUBLIC cxx_std_20)

target_compile_definitions(duct_core PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_LINUX)
endif()

# Tracy profiler integration (off by default in Phase 0)
option(DUCT_ENABLE_PROFILING "Enable Tracy profiler integration" OFF)
if(DUCT_ENABLE_PROFILING)
    find_package(Tracy CONFIG REQUIRED)
    target_compile_definitions(duct_core PUBLIC DUCT_ENABLE_PROFILING)
    target_link_libraries(duct_core PUBLIC Tracy::TracyClient)
endif()

duct_set_target_warnings(duct_core)
duct_target_precompiled_headers(duct_core)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    identity/asset_id.h
    identity/artifact_id.h
    identity/typed_guid.h
    core.cpp
    core.h
    identity/entity_handle.h
    identity/scene_entity_id.h
    error/assert.h
    error/error.cpp
    error/error_code.h
    error/result.h
    identity/guid.cpp
    identity/guid.h
    hash/sha256.cpp
    hash/sha256.h
    hash/stable_type_hash.h
    math/angle.h
    math/bvh.h
    math/color.h
    math/constants.h
    math/culling.h
    math/curves.h
    math/double2.h
    math/double3.h
    math/double4.h
    math/dual_quat.h
    math/elementary.h
    math/epsilon.h
    math/fast_math.h
    math/geometry.h
    math/geometry_primitives.h
    math/int2.h
    math/int3.h
    math/int4.h
    math/intersections.h
    math/large_world.h
    math/math.h
    math/mat3.h
    math/mat4.h
    math/math_utils.h
    math/noise.h
    math/packing.h
    math/picking.h
    math/projection.h
    math/quat.h
    math/random.h
    math/rect.h
    math/sampling.h
    math/simd.h
    math/simd_math.h
    math/simd_math.cpp
    math/spatial_code.h
    math/swizzle.h
    math/transform.h
    math/vec2.h
    math/vec3.h
    math/vec4.h
    memory/allocation_desc.h
    memory/allocation_report.h
    memory/allocator.h
    memory/checked_math.h
    memory/default_allocator.h
    memory/default_allocator.cpp
    memory/pool_allocator.h
    memory/pool_allocator.cpp
    memory/scratch_allocator.h
    memory/scratch_allocator.cpp
    memory/linear_allocator.h
    memory/linear_allocator.cpp
    memory/memory.h
    memory/memory.cpp
    log/log.cpp
    log/log.h
    log/log_sinks.cpp
    log/log_sinks.h
    config/cvar.h
    config/cvar.cpp
    config/engine_config.h
    config/engine_config.cpp
    profiler/profiler.h
    profiler/profiler.cpp
    io/vfs.h
    io/vfs.cpp
    reflection/type_registry.h
    reflection/type_registry.cpp
)
