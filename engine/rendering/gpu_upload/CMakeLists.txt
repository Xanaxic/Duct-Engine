add_library(duct_gpu_upload STATIC
    gpu_upload.cpp
    mesh_upload.h
    mesh_upload.cpp
)

target_include_directories(duct_gpu_upload PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_gpu_upload PUBLIC cxx_std_20)
target_link_libraries(duct_gpu_upload PUBLIC
    duct_core
    duct_resource
    duct_gpu_runtime
    duct_rhi
)

duct_set_target_warnings(duct_gpu_upload)
duct_target_precompiled_headers(duct_gpu_upload)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    gpu_upload.cpp
    mesh_upload.h
    mesh_upload.cpp
)
