include(GoogleTest)

find_package(GTest CONFIG REQUIRED)

function(duct_add_gtest target_name)
    set(options)
    set(one_value_args)
    set(multi_value_args SOURCES LIBS LABELS PROPERTIES)
    cmake_parse_arguments(DUCT_TEST "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(NOT DUCT_TEST_SOURCES)
        message(FATAL_ERROR "duct_add_gtest(${target_name}) requires SOURCES")
    endif()

    if(NOT DUCT_TEST_LABELS)
        message(FATAL_ERROR "duct_add_gtest(${target_name}) requires LABELS")
    endif()

    add_executable(${target_name}
        ${DUCT_TEST_SOURCES}
    )

    target_link_libraries(${target_name} PRIVATE
        ${DUCT_TEST_LIBS}
        duct_test_shared
        GTest::gtest_main
    )

    duct_set_target_warnings(${target_name})
    duct_copy_runtime_dlls(${target_name})

    string(REPLACE ";" "\\\\;" DUCT_TEST_LABELS_ESCAPED "${DUCT_TEST_LABELS}")
    set(DUCT_TEST_PROPERTIES LABELS "${DUCT_TEST_LABELS_ESCAPED}" ${DUCT_TEST_PROPERTIES})

    gtest_discover_tests(${target_name}
        TEST_PREFIX "${target_name}::"
        PROPERTIES ${DUCT_TEST_PROPERTIES}
    )
endfunction()
