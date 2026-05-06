set(_DUCT_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(_DUCT_LOCAL_VCPKG_TOOLCHAIN
    "${_DUCT_REPO_ROOT}/extern/vcpkg/scripts/buildsystems/vcpkg.cmake")
set(_DUCT_LOCAL_VCPKG_EXE
    "${_DUCT_REPO_ROOT}/extern/vcpkg/vcpkg.exe")

if(EXISTS "${_DUCT_LOCAL_VCPKG_TOOLCHAIN}" AND EXISTS "${_DUCT_LOCAL_VCPKG_EXE}")
    message(STATUS "Duct vcpkg: using local vcpkg toolchain: ${_DUCT_LOCAL_VCPKG_TOOLCHAIN}")
    include("${_DUCT_LOCAL_VCPKG_TOOLCHAIN}")
    return()
endif()

if(DEFINED VCPKG_MANIFEST_INSTALL)
    set(_DUCT_VCPKG_MANIFEST_INSTALL "${VCPKG_MANIFEST_INSTALL}")
endif()

if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    if(CMAKE_HOST_WIN32)
        set(VCPKG_TARGET_TRIPLET "x64-windows" CACHE STRING "vcpkg target triplet")
    elseif(CMAKE_HOST_UNIX)
        set(VCPKG_TARGET_TRIPLET "x64-linux" CACHE STRING "vcpkg target triplet")
    endif()
endif()

if(NOT DEFINED VCPKG_INSTALLED_DIR)
    set(VCPKG_INSTALLED_DIR "${_DUCT_REPO_ROOT}/build/debug/vcpkg_installed"
        CACHE PATH "Duct Engine fallback vcpkg installed directory")
endif()

set(_DUCT_VCPKG_PREFIX "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
if(NOT EXISTS "${_DUCT_VCPKG_PREFIX}")
    message(FATAL_ERROR
        "Local vcpkg toolchain was not found at ${_DUCT_LOCAL_VCPKG_TOOLCHAIN}, "
        "and fallback vcpkg package prefix was not found at ${_DUCT_VCPKG_PREFIX}. "
        "Install/bootstrap extern/vcpkg or provide VCPKG_INSTALLED_DIR and "
        "VCPKG_TARGET_TRIPLET.")
endif()

message(STATUS
    "Duct vcpkg: complete local vcpkg toolchain not found "
    "(toolchain=${_DUCT_LOCAL_VCPKG_TOOLCHAIN}, exe=${_DUCT_LOCAL_VCPKG_EXE}); "
    "using fallback installed prefix: ${_DUCT_VCPKG_PREFIX}")

list(PREPEND CMAKE_PREFIX_PATH "${_DUCT_VCPKG_PREFIX}")
list(PREPEND CMAKE_MODULE_PATH "${_DUCT_VCPKG_PREFIX}/share/stb")

set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" CACHE STRING "CMake package prefixes" FORCE)
set(CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH}" CACHE STRING "CMake module paths" FORCE)

unset(_DUCT_REPO_ROOT)
unset(_DUCT_LOCAL_VCPKG_TOOLCHAIN)
unset(_DUCT_LOCAL_VCPKG_EXE)
unset(_DUCT_VCPKG_PREFIX)
