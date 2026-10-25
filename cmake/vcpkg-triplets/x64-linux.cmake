# Pinned vcpkg defaults, self-contained so external VCPKG_ROOT layouts work too.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)

if(PORT STREQUAL "directxtex")
    # Keep Debug configuration and symbols; optimize only the CPU texture codec dependency.
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG
        "-DCMAKE_C_FLAGS_DEBUG:STRING=-g -O2"
        "-DCMAKE_CXX_FLAGS_DEBUG:STRING=-g -O2"
    )
endif()
