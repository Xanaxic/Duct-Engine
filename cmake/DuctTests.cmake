include(GoogleTest)

find_package(GTest CONFIG REQUIRED)

option(DUCT_COPY_TEST_RUNTIME_DLLS
    "Copy runtime DLLs beside each GoogleTest executable instead of using the CTest launcher PATH"
    OFF)

function(duct_add_runtime_test target_name test_name)
    if(NOT TARGET ${target_name})
        message(FATAL_ERROR "duct_add_runtime_test(${target_name} ${test_name}) requires a target")
    endif()

    get_property(_duct_test_launcher TARGET ${target_name} PROPERTY TEST_LAUNCHER)
    if(_duct_test_launcher)
        add_test(NAME ${test_name}
            COMMAND ${_duct_test_launcher} $<TARGET_FILE:${target_name}> ${ARGN}
        )
    else()
        add_test(NAME ${test_name}
            COMMAND $<TARGET_FILE:${target_name}> ${ARGN}
        )
    endif()
endfunction()

function(duct_add_gtest target_name)
    set(options)
    set(one_value_args)
    set(multi_value_args SOURCES LIBS LABELS PROPERTIES)
    cmake_parse_arguments(DUCT_TEST "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if("duct_test_shared" IN_LIST DUCT_TEST_LIBS)
        message(FATAL_ERROR
            "duct_add_gtest(${target_name}) links duct_test_shared automatically; remove it from LIBS")
    endif()

    if(NOT DUCT_TEST_SOURCES)
        message(FATAL_ERROR "duct_add_gtest(${target_name}) requires SOURCES")
    endif()

    if(NOT DUCT_TEST_LABELS)
        message(FATAL_ERROR "duct_add_gtest(${target_name}) requires LABELS")
    endif()

    add_executable(${target_name}
        ${DUCT_TEST_SOURCES}
    )
    if(WIN32)
        target_sources(${target_name} PRIVATE
            ${PROJECT_SOURCE_DIR}/resources/windows/file_io.manifest
        )
    endif()

    target_link_libraries(${target_name} PRIVATE
        ${DUCT_TEST_LIBS}
        duct_test_shared
        GTest::gtest_main
    )

    if(("duct_platform" IN_LIST DUCT_TEST_LIBS OR "duct_application" IN_LIST DUCT_TEST_LIBS)
       AND DEFINED DUCT_PLATFORM_ABI_HEADERS)
        duct_sources_depend_on_headers(
            SOURCES ${DUCT_TEST_SOURCES}
            HEADERS ${DUCT_PLATFORM_ABI_HEADERS}
        )
    endif()

    duct_set_target_warnings(${target_name})
    if(DUCT_COPY_TEST_RUNTIME_DLLS)
        duct_copy_runtime_dlls(${target_name})
    else()
        duct_configure_test_runtime_dlls(${target_name})
    endif()

    # GoogleTest switched gtest_discover_tests() to PARSE_ARGV in CMake 3.31.
    # Older releases repeatedly expand PROPERTIES as an unquoted list, so label
    # lists need legacy escaping to remain a single property value.
    if(CMAKE_VERSION VERSION_LESS 3.31)
        # Five escapes must reach GoogleTestAddTests.cmake so it serializes a
        # bracket-quoted list value; three earlier expansions consume one each.
        string(REPEAT "\\" 8 DUCT_TEST_LEGACY_LABEL_ESCAPE)
        string(REPLACE ";"
            "${DUCT_TEST_LEGACY_LABEL_ESCAPE};"
            DUCT_TEST_LABELS_ESCAPED
            "${DUCT_TEST_LABELS}"
        )
    else()
        string(REPLACE ";" "\\\\;" DUCT_TEST_LABELS_ESCAPED "${DUCT_TEST_LABELS}")
    endif()
    set(DUCT_TEST_PROPERTIES LABELS "${DUCT_TEST_LABELS_ESCAPED}" ${DUCT_TEST_PROPERTIES})

    # PRE_TEST avoids stale *_NOT_BUILT placeholders after interrupted incremental builds.
    # This discovery path (GoogleTestAddTests + PRE_TEST + DISCOVERY_TIMEOUT) requires
    # CMake >= 4.2; cmake_minimum_required stays 3.21, and 3.21-4.1 does not guarantee it.
    gtest_discover_tests(${target_name}
        TEST_PREFIX "${target_name}::"
        DISCOVERY_MODE PRE_TEST
        DISCOVERY_TIMEOUT 30
        PROPERTIES ${DUCT_TEST_PROPERTIES}
    )
endfunction()
