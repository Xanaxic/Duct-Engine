cmake_minimum_required(VERSION 3.21)

# Use CMake's MSVC debug information abstraction when available.
# This must be set before project()/enable_language() for CMP0141.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE ON)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
else()
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE OFF)
endif()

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

if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    foreach(config DEBUG RELWITHDEBINFO)
        foreach(flag_var CMAKE_CXX_FLAGS_${config} CMAKE_C_FLAGS_${config})
            if(DEFINED ${flag_var})
                string(REPLACE "/Zi" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "-Zi" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "/ZI" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "-ZI" "" ${flag_var} "${${flag_var}}")
                if(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE)
                    string(REPLACE "/Z7" "" ${flag_var} "${${flag_var}}")
                    string(REPLACE "-Z7" "" ${flag_var} "${${flag_var}}")
                endif()
                if(NOT DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE AND
                   NOT "${${flag_var}}" MATCHES "(^| )[/-]Z7($| )")
                    string(APPEND ${flag_var} " /Z7")
                endif()
                set(${flag_var} "${${flag_var}}" CACHE STRING
                    "MSVC ${config} flags without external compile PDB debug info" FORCE)
            endif()
        endforeach()
    endforeach()
endif()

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
add_subdirectory(tools/asset_importer)

if(DUCT_ENABLE_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
