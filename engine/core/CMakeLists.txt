add_library(duct_core STATIC
    core.cpp
    core.h
    error/assert.h
    error/error_code.h
    error/result.h
    math/math.h
    memory/allocator.h
    log/log.h
    config/cvar.h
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
    error/error_code.h
    error/result.h
    math/math.h
    memory/allocator.h
    log/log.h
    config/cvar.h
    profiler/profiler.h
    io/vfs.h
    reflection/type_registry.h
)
