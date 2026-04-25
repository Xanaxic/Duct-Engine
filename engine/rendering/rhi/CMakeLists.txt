add_library(duct_rhi STATIC
    rhi.cpp
    rhi_device.h
    ../vulkan/vk_device.h
)

target_include_directories(duct_rhi PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi PUBLIC cxx_std_20)
target_link_libraries(duct_rhi PUBLIC duct_core)

duct_set_target_warnings(duct_rhi)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/.. FILES
    rhi.cpp
    rhi_device.h
    ../vulkan/vk_device.h
)
