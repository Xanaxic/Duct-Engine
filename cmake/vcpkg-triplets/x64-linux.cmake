include("${CMAKE_CURRENT_LIST_DIR}/../../extern/vcpkg/triplets/x64-linux.cmake")

if(PORT STREQUAL "directxtex")
    # Keep Debug configuration and symbols; optimize only the CPU texture codec dependency.
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG
        "-DCMAKE_C_FLAGS_DEBUG:STRING=-g -O2"
        "-DCMAKE_CXX_FLAGS_DEBUG:STRING=-g -O2"
    )
endif()
