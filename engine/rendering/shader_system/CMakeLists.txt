add_library(duct_shader_system STATIC
    pipeline_cache.cpp
    pipeline_cache.h
    shader_library.cpp
    shader_library.h
    shader_types.cpp
    shader_types.h
)

target_include_directories(duct_shader_system PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_shader_system PUBLIC cxx_std_20)

target_link_libraries(duct_shader_system PUBLIC
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_shader_system)
duct_target_precompiled_headers(duct_shader_system)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    pipeline_cache.cpp
    pipeline_cache.h
    shader_library.cpp
    shader_library.h
    shader_types.cpp
    shader_types.h
)
