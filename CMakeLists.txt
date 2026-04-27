cmake_minimum_required(VERSION 3.21)

set(DUCT_LOCAL_VCPKG_TOOLCHAIN
    "${CMAKE_CURRENT_LIST_DIR}/extern/vcpkg/scripts/buildsystems/vcpkg.cmake")

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "${DUCT_LOCAL_VCPKG_TOOLCHAIN}")
    set(CMAKE_TOOLCHAIN_FILE "${DUCT_LOCAL_VCPKG_TOOLCHAIN}"
        CACHE FILEPATH "Duct Engine vcpkg toolchain")
endif()

project(DuctEngine VERSION 0.1.0 LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(DUCT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(DUCT_ENABLE_TESTS "Build Duct Engine tests" ON)
option(DUCT_ENABLE_GPU_TESTS "Enable GPU and window integration tests (requires Vulkan GPU and display)" OFF)

include(CompilerWarnings)

if(WIN32)
    enable_language(RC)
endif()

add_subdirectory(engine)
add_subdirectory(runtime-app)
add_subdirectory(editor-app)

if(DUCT_ENABLE_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
