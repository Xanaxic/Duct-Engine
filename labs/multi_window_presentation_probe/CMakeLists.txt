add_executable(multi_window_presentation_probe
    d3d12_multi_window_probe.h
    d3d12_multi_window_probe.cpp
    main.cpp
    probe_common.h
    probe_common.cpp
    README.md
    vulkan_multi_window_probe.h
    vulkan_multi_window_probe.cpp
    windows/multi_window_presentation_probe.manifest
)

find_package(SDL3 CONFIG REQUIRED)
find_package(Vulkan REQUIRED)

set(DUCT_M1_PROBE_WINDOWS_SDK_VERSION "$ENV{WindowsSDKVersion}")
string(REGEX REPLACE "[/\\\\]+$" "" DUCT_M1_PROBE_WINDOWS_SDK_VERSION
    "${DUCT_M1_PROBE_WINDOWS_SDK_VERSION}")
if(DUCT_M1_PROBE_WINDOWS_SDK_VERSION STREQUAL "")
    set(DUCT_M1_PROBE_WINDOWS_SDK_VERSION "unknown")
endif()

target_include_directories(multi_window_presentation_probe PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(multi_window_presentation_probe PRIVATE cxx_std_20)

target_compile_definitions(multi_window_presentation_probe PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    DUCT_M1_PROBE_WINDOWS_SDK_VERSION="${DUCT_M1_PROBE_WINDOWS_SDK_VERSION}"
    DUCT_M1_PROBE_COMPILER_ID="${CMAKE_CXX_COMPILER_ID}"
    DUCT_M1_PROBE_COMPILER_VERSION="${CMAKE_CXX_COMPILER_VERSION}"
)

target_link_libraries(multi_window_presentation_probe
    PRIVATE duct_core
            SDL3::SDL3
            d3d12
            dwmapi
            dxgi
            dxguid
            gdi32
            shcore
            user32
            version
            Vulkan::Vulkan
)

duct_set_target_warnings(multi_window_presentation_probe)
duct_target_precompiled_headers(multi_window_presentation_probe)
duct_copy_runtime_dlls(multi_window_presentation_probe)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    d3d12_multi_window_probe.h
    d3d12_multi_window_probe.cpp
    main.cpp
    probe_common.h
    probe_common.cpp
    README.md
    vulkan_multi_window_probe.h
    vulkan_multi_window_probe.cpp
    windows/multi_window_presentation_probe.manifest
)
