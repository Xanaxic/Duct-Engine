cmake_minimum_required(VERSION 3.21)

# Use CMake's MSVC debug information abstraction when available.
# This must be set before project()/enable_language() for CMP0141.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE ON)
    if(NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
        set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
            "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
    endif()
else()
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE OFF)
endif()

set(DUCT_LOCAL_VCPKG_TOOLCHAIN
    "${CMAKE_CURRENT_LIST_DIR}/cmake/duct_vcpkg_toolchain.cmake")

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "${DUCT_LOCAL_VCPKG_TOOLCHAIN}")
    set(CMAKE_TOOLCHAIN_FILE "${DUCT_LOCAL_VCPKG_TOOLCHAIN}"
        CACHE FILEPATH "Duct Engine vcpkg toolchain")
endif()

set(VCPKG_APPLOCAL_DEPS OFF CACHE BOOL
    "Duct Engine stages runtime DLLs explicitly through DuctRuntimeDlls" FORCE)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(CMAKE_HOST_WIN32 AND CMAKE_CXX_COMPILER MATCHES "^(clang-cl|clang-cl\\.exe)$")
    set(DUCT_LLVM_TOOL_HINTS
        "$ENV{DUCT_LLVM_BIN}"
        "D:/Compiler/LLVM-x64/bin"
        "C:/Program Files/LLVM/bin"
        "C:/Program Files (x86)/LLVM/bin")

    find_program(DUCT_CLANG_CL_COMPILER clang-cl.exe HINTS ${DUCT_LLVM_TOOL_HINTS})
    if(DUCT_CLANG_CL_COMPILER)
        set(CMAKE_CXX_COMPILER "${DUCT_CLANG_CL_COMPILER}"
            CACHE FILEPATH "Resolved clang-cl compiler path" FORCE)
    endif()

    find_program(DUCT_LLD_LINKER lld-link.exe HINTS ${DUCT_LLVM_TOOL_HINTS})
    if(DUCT_LLD_LINKER AND CMAKE_LINKER MATCHES "^(lld-link|lld-link\\.exe)$")
        set(CMAKE_LINKER "${DUCT_LLD_LINKER}"
            CACHE FILEPATH "Resolved lld-link path" FORCE)
    endif()

    find_program(DUCT_LLVM_RC_COMPILER llvm-rc.exe HINTS ${DUCT_LLVM_TOOL_HINTS})
    if(DUCT_LLVM_RC_COMPILER AND CMAKE_RC_COMPILER MATCHES "^(llvm-rc|llvm-rc\\.exe)$")
        set(CMAKE_RC_COMPILER "${DUCT_LLVM_RC_COMPILER}"
            CACHE FILEPATH "Resolved llvm-rc path" FORCE)
    endif()

    find_program(DUCT_LLVM_OBJDUMP llvm-objdump.exe HINTS ${DUCT_LLVM_TOOL_HINTS})
    if(DUCT_LLVM_OBJDUMP)
        set(DUCT_RUNTIME_DEPENDENCIES_TOOL "objdump"
            CACHE STRING "Runtime dependency scanner tool")
        set(DUCT_RUNTIME_DEPENDENCIES_COMMAND "${DUCT_LLVM_OBJDUMP}"
            CACHE FILEPATH "Runtime dependency scanner command")
    endif()
endif()

project(DuctEngine VERSION 0.1.0 LANGUAGES CXX)

if(CMAKE_HOST_WIN32
   AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
   AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    find_program(DUCT_WINDOWS_MANIFEST_TOOL mt.exe)
    if(NOT DUCT_WINDOWS_MANIFEST_TOOL)
        message(FATAL_ERROR
            "clang-cl builds require the Windows SDK mt.exe manifest tool")
    endif()
    # llvm-mt 21 namespaces requestedExecutionLevel attributes while merging a custom manifest,
    # producing an executable that the Windows SideBySide loader rejects. The Windows SDK tool is
    # the authoritative merger for PE application manifests.
    set(CMAKE_MT "${DUCT_WINDOWS_MANIFEST_TOOL}"
        CACHE FILEPATH "Windows application manifest tool" FORCE)
    set(CMAKE_MT "${DUCT_WINDOWS_MANIFEST_TOOL}")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(CMAKE_CXX17_STANDARD_COMPILE_OPTION "/std:c++17")
    set(CMAKE_CXX17_EXTENSION_COMPILE_OPTION "/std:c++17")
    set(CMAKE_CXX20_STANDARD_COMPILE_OPTION "/std:c++20")
    set(CMAKE_CXX20_EXTENSION_COMPILE_OPTION "/std:c++20")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/Zc:preprocessor>")

    foreach(feature cxx_std_17 cxx_std_20)
        if(NOT "${feature}" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
            list(APPEND CMAKE_CXX_COMPILE_FEATURES ${feature})
        endif()
    endforeach()
endif()

if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/EHsc>")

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

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # MSVC Debug objects already embed /Z7 debug info. Disabling incremental linking (.ilk) and
    # using /DEBUG:FASTLINK on non-ASan Debug binaries prevents monotonic multi-GiB PDB/ILK bloat
    # across test executables and repeated editor links while keeping local debugger support.
    add_link_options($<$<CONFIG:Debug>:/INCREMENTAL:NO>)
    if(NOT CMAKE_EXE_LINKER_FLAGS MATCHES "fsanitize=address")
        add_link_options($<$<CONFIG:Debug>:/DEBUG:FASTLINK>)
    endif()
endif()

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(DUCT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(DUCT_ENABLE_TESTS "Build Duct Engine tests" ON)
option(DUCT_ENABLE_GPU_TESTS "Enable GPU and window integration tests (requires GPU backend and display)" OFF)
option(DUCT_BUILD_LABS "Build experimentation labs under labs/ (sandbox executables, not shipped)" OFF)
option(DUCT_REQUIRE_SHADER_VALIDATION_TOOLS
    "Require GLSL/SPIR-V validation tools during configure" OFF)

include(CompilerWarnings)
include(DuctHeaderDependencies)
include(DuctPrecompiledHeaders)
include(DuctRuntimeDlls)
if(DUCT_ENABLE_TESTS)
    include(DuctTests)
endif()

# MSVC NMake dependency scanning can fail to persist localized /showIncludes output
# into depfiles on non-English toolchains. Keep layout-sensitive platform headers
# as explicit object prerequisites for targets that include them.
set(DUCT_PLATFORM_ABI_HEADERS
    "${PROJECT_SOURCE_DIR}/engine/platform/display.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/event.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/input.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/platform.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/timer.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/vulkan_surface.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/window_id.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/window_types.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/window.h"
    "${PROJECT_SOURCE_DIR}/engine/platform/sdl3/sdl3_event_converter.h"
)

if(WIN32)
    enable_language(RC)
endif()

if(DUCT_ENABLE_TESTS)
    enable_testing()
endif()

add_subdirectory(engine)
add_subdirectory(runtime-app)
add_subdirectory(editor-app)
add_subdirectory(tools/asset_database)
add_subdirectory(tools/asset_manifest_io)
add_subdirectory(tools/texture_codec)
add_subdirectory(tools/asset_importer)
add_subdirectory(tools/generate_editor_box)
add_subdirectory(shaders)

if(DUCT_BUILD_LABS)
    add_subdirectory(labs)
endif()

if(DUCT_ENABLE_TESTS)
    add_subdirectory(tests)
endif()
