add_executable(startup_handoff_probe
    captured_window_frame.h
    captured_window_frame.cpp
    d3d12_handoff_probe.h
    d3d12_handoff_probe.cpp
    main.cpp
    probe_evidence.h
    probe_evidence.cpp
    probe_options.h
    probe_options.cpp
    sdl_workspace_window.h
    sdl_workspace_window.cpp
    win32_probe_support.h
    win32_probe_support.cpp
    win32_splash_window.h
    win32_splash_window.cpp
    vulkan_handoff_probe.h
    vulkan_handoff_probe.cpp
    windows/startup_handoff_probe.manifest
)

find_package(SDL3 CONFIG REQUIRED)
find_package(Vulkan REQUIRED)

set(DUCT_PROBE_WINDOWS_SDK_VERSION "$ENV{WindowsSDKVersion}")
string(REGEX REPLACE "[/\\\\]+$" "" DUCT_PROBE_WINDOWS_SDK_VERSION
    "${DUCT_PROBE_WINDOWS_SDK_VERSION}")
if(DUCT_PROBE_WINDOWS_SDK_VERSION STREQUAL "")
    set(DUCT_PROBE_WINDOWS_SDK_VERSION "unknown")
endif()

target_include_directories(startup_handoff_probe PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(startup_handoff_probe PRIVATE cxx_std_20)

target_compile_definitions(startup_handoff_probe PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    DUCT_PROBE_WINDOWS_SDK_VERSION="${DUCT_PROBE_WINDOWS_SDK_VERSION}"
)

target_link_libraries(startup_handoff_probe
    PRIVATE duct_core
            SDL3::SDL3
            d3d12
            dwmapi
            dxgi
            dxguid
            gdi32
            ole32
            shcore
            user32
            version
            windowscodecs
            Vulkan::Vulkan
)

duct_set_target_warnings(startup_handoff_probe)
duct_target_precompiled_headers(startup_handoff_probe)
duct_copy_runtime_dlls(startup_handoff_probe)

add_custom_command(TARGET startup_handoff_probe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:startup_handoff_probe>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/startup_background.jpg"
        "$<TARGET_FILE_DIR:startup_handoff_probe>/assets/startup_background.jpg"
    VERBATIM
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    captured_window_frame.h
    captured_window_frame.cpp
    d3d12_handoff_probe.h
    d3d12_handoff_probe.cpp
    main.cpp
    probe_evidence.h
    probe_evidence.cpp
    probe_options.h
    probe_options.cpp
    sdl_workspace_window.h
    sdl_workspace_window.cpp
    win32_probe_support.h
    win32_probe_support.cpp
    win32_splash_window.h
    win32_splash_window.cpp
    vulkan_handoff_probe.h
    vulkan_handoff_probe.cpp
    windows/startup_handoff_probe.manifest
)
