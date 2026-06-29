add_library(duct_render_pipeline_forward_runtime_provider STATIC
    forward_runtime_provider.cpp
    forward_runtime_provider.h
)

target_include_directories(duct_render_pipeline_forward_runtime_provider PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_pipeline_forward_runtime_provider PUBLIC cxx_std_20)

target_link_libraries(duct_render_pipeline_forward_runtime_provider PUBLIC
    duct_render_runtime
)

target_link_libraries(duct_render_pipeline_forward_runtime_provider PRIVATE
    duct_render_pipeline_forward
)

duct_set_target_warnings(duct_render_pipeline_forward_runtime_provider)
duct_target_precompiled_headers(duct_render_pipeline_forward_runtime_provider)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    forward_runtime_provider.cpp
    forward_runtime_provider.h
)
