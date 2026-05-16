add_library(duct_test_shared INTERFACE)

target_include_directories(duct_test_shared INTERFACE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_test_shared INTERFACE cxx_std_20)
