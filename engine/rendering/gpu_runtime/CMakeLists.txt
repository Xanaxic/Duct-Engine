add_library(duct_gpu_runtime STATIC
    gpu_runtime.h
    gpu_runtime.cpp
)

target_include_directories(duct_gpu_runtime PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_gpu_runtime PUBLIC cxx_std_20)
target_link_libraries(duct_gpu_runtime PUBLIC
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_gpu_runtime)
duct_target_precompiled_headers(duct_gpu_runtime)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    gpu_runtime.h
    gpu_runtime.cpp
)
