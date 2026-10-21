include("${CMAKE_CURRENT_LIST_DIR}/../../extern/vcpkg/triplets/x64-windows.cmake")

if(PORT STREQUAL "directxtex")
    # Replace, rather than append to, /Od /Ob0 /RTC1. Keep the Debug CRT and symbols.
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG
        "-DCMAKE_C_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2"
        "-DCMAKE_CXX_FLAGS_DEBUG:STRING=/MDd /Z7 /O2 /Ob2"
    )
endif()
