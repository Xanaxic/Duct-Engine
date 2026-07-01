add_library(duct_render_transient_runtime STATIC
    transient_resource_pool.h
    transient_resource_pool.cpp
    gpu_runtime_ledger_sink.h
    gpu_runtime_ledger_sink.cpp
    frame_graph_physicalize.h
    frame_graph_physicalize.cpp
)

target_include_directories(duct_render_transient_runtime PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_transient_runtime PUBLIC cxx_std_20)
target_link_libraries(duct_render_transient_runtime PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_gpu_runtime
    duct_render_core
)

duct_set_target_warnings(duct_render_transient_runtime)
duct_target_precompiled_headers(duct_render_transient_runtime)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    transient_resource_pool.h
    transient_resource_pool.cpp
    gpu_runtime_ledger_sink.h
    gpu_runtime_ledger_sink.cpp
    frame_graph_physicalize.h
    frame_graph_physicalize.cpp
)
