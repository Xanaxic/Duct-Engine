# Pinned vcpkg defaults, self-contained so external VCPKG_ROOT layouts work too.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

if(PORT STREQUAL "directxtex")
    # Replace, rather than append to, /Od /Ob0 /RTC1. Keep the Debug CRT and symbols.
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG
        "-DCMAKE_C_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2"
        "-DCMAKE_CXX_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2"
    )
endif()
