add_library(duct_postprocess STATIC
    postprocess_types.h
    bloom_pass.h
    bloom_pass.cpp
    taa_pass.h
    taa_pass.cpp
    cas_pass.h
    cas_pass.cpp
    exposure_pass.h
    exposure_pass.cpp
    tonemap_pass.h
    tonemap_pass.cpp
    post_chain.h
    post_chain.cpp
)

target_include_directories(duct_postprocess PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_postprocess PUBLIC
    duct_core
    duct_rhi
    duct_gpu_runtime
    duct_frame_graph
    duct_render_core
    duct_shader_system
)

target_compile_features(duct_postprocess PUBLIC cxx_std_20)

target_compile_definitions(duct_postprocess PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_postprocess PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_postprocess PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_postprocess)
duct_target_precompiled_headers(duct_postprocess)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    postprocess_types.h
    bloom_pass.h
    bloom_pass.cpp
    taa_pass.h
    taa_pass.cpp
    cas_pass.h
    cas_pass.cpp
    exposure_pass.h
    exposure_pass.cpp
    tonemap_pass.h
    tonemap_pass.cpp
    post_chain.h
    post_chain.cpp
)
