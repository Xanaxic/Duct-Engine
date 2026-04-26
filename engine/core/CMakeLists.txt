add_library(duct_core STATIC
    core.cpp
    core.h
    error/assert.h
    error/error.cpp
    error/error_code.h
    error/result.h
    math/color.h
    math/constants.h
    math/geometry.h
    math/mat3.h
    math/simd_math.h
    math/simd_math.cpp
    math/mat4.h
    math/math.h
    math/math_utils.h
    math/quat.h
    math/simd.h
    math/simd_math.h
    math/simd_math.cpp
    math/vec2.h
    math/vec3.h
    math/vec4.h
    memory/allocator.h
    memory/default_allocator.h
    memory/default_allocator.cpp
    memory/pool_allocator.h
    memory/pool_allocator.cpp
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
    profiler/profiler.h
    io/vfs.h
    reflection/type_registry.h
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

duct_set_target_warnings(duct_core)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    core.cpp
    core.h
    error/assert.h
    error/error.cpp
    error/error_code.h
    error/result.h
    math/color.h
    log/log.cpp
    math/constants.h
    math/geometry.h
    math/math.h
    math/mat3.h
    math/mat4.h
    math/math_utils.h
    math/quat.h
    math/simd.h
    math/simd_math.h
    math/simd_math.cpp
    math/vec2.h
    math/vec3.h
    math/vec4.h
    memory/allocator.h
    memory/default_allocator.h
    memory/default_allocator.cpp
    memory/pool_allocator.h
    memory/pool_allocator.cpp
    memory/linear_allocator.h
    memory/linear_allocator.cpp
    memory/memory.h
    memory/memory.cpp
    log/log.h
    log/log_sinks.cpp
    log/log_sinks.h
    config/cvar.h
    profiler/profiler.h
    io/vfs.h
    reflection/type_registry.h
)
