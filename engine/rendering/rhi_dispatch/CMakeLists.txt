add_library(duct_rhi_dispatch STATIC
    rhi_dispatch.cpp
)

target_include_directories(duct_rhi_dispatch PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi_dispatch PUBLIC cxx_std_20)

target_link_libraries(duct_rhi_dispatch PUBLIC
    duct_rhi
    duct_rhi_vulkan
)

if(DUCT_RHI_ENABLE_D3D12)
    target_link_libraries(duct_rhi_dispatch PUBLIC duct_rhi_d3d12)
    target_compile_definitions(duct_rhi_dispatch PRIVATE
        DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED
        DUCT_RHI_D3D12_PRESENT_READY
    )
else()
    target_compile_definitions(duct_rhi_dispatch PRIVATE DUCT_RHI_D3D12_DISABLED)
endif()

duct_set_target_warnings(duct_rhi_dispatch)
duct_target_precompiled_headers(duct_rhi_dispatch)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    rhi_dispatch.cpp
)
