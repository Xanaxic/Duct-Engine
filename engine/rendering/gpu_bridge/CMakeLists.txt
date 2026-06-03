add_library(duct_gpu_bridge STATIC
    gpu_resource_bridge.h
    gpu_resource_bridge.cpp
)

target_include_directories(duct_gpu_bridge PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_gpu_bridge PUBLIC cxx_std_20)
target_link_libraries(duct_gpu_bridge PUBLIC duct_core duct_rhi)

duct_set_target_warnings(duct_gpu_bridge)
duct_target_precompiled_headers(duct_gpu_bridge)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    gpu_resource_bridge.h
    gpu_resource_bridge.cpp
)