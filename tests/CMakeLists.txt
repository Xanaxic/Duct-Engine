find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_test(
    NAME duct_py_tools_tests
    COMMAND
        ${Python3_EXECUTABLE} -m pytest
        ${PROJECT_SOURCE_DIR}/tools/tests
        ${PROJECT_SOURCE_DIR}/tools/build_test/tests
        -q
)
set_tests_properties(duct_py_tools_tests PROPERTIES
    LABELS "unit;tools"
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
)

set(duct_real_model_test_sources
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/test_gpu_real_model_e2e.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/test_real_model_golden.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/test_real_model_comparison.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/real_model_render_resources.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/real_model_frame_capture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integration/rendering/real_model/real_model_golden_frames.cpp
)

add_subdirectory(shared)
add_subdirectory(compile/result_macros)
add_subdirectory(compile/ui_public_consumers)
add_subdirectory(unit)
add_subdirectory(benchmark EXCLUDE_FROM_ALL)
add_subdirectory(integration)
add_subdirectory(data)
