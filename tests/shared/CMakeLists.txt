add_library(duct_test_shared INTERFACE)

target_include_directories(duct_test_shared INTERFACE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_test_shared INTERFACE cxx_std_20)

target_compile_definitions(duct_test_shared INTERFACE
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
    DUCT_SHADER_PACKAGE_ROOT="${PROJECT_SOURCE_DIR}/shaders"
)

add_library(duct_test_mock_rhi STATIC
    rendering/mock_rhi_device.h
    rendering/mock_rhi_device.cpp
)
target_link_libraries(duct_test_mock_rhi
    PUBLIC duct_rhi
    PRIVATE duct_platform
)
duct_set_target_warnings(duct_test_mock_rhi)
