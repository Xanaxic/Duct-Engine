set(DUCT_PLATFORM_SOURCES
    timer.cpp
    event.cpp
    input.cpp
    file_manager.cpp
    native_dialog.cpp
    window_chrome_internal.cpp
    win32/window_chrome_win32.cpp
    win32/window_chrome_sdl3_win32.cpp
    sdl3/display_snapshot_sdl3_internal.cpp
    sdl3/event_wait_sdl3_internal.cpp
    sdl3/multi_window_capabilities_sdl3_internal.cpp
    sdl3/platform_sdl3.cpp
    sdl3/pointer_routing_sdl3_internal.cpp
    sdl3/resize_event_policy_sdl3_internal.cpp
    sdl3/video_driver_policy_sdl3_internal.cpp
    sdl3/window_registry_sdl3_internal.cpp
    sdl3/window_surface_policy_sdl3_internal.cpp
    sdl3/window_sdl3.cpp
    sdl3/cursor_sdl3.cpp
    sdl3/sdl3_event_converter.cpp
    sdl3/vulkan_surface_sdl3.cpp
)

set(DUCT_PLATFORM_HEADERS
    platform.h
    display.h
    event.h
    window_id.h
    window_types.h
    window.h
    window_chrome.h
    vulkan_surface.h
    timer.h
    input.h
    file_manager.h
    native_dialog.h
    win32/window_chrome_win32.h
    sdl3/sdl3_platform.h
    sdl3/sdl3_event_converter.h
    sdl3/window_sdl3_internal.h
)

set(DUCT_PLATFORM_PRIVATE_HEADERS
    native_dialog_backend_internal.h
    window_chrome_internal.h
    sdl3/display_snapshot_sdl3_internal.h
    sdl3/event_wait_sdl3_internal.h
    sdl3/multi_window_capabilities_sdl3_internal.h
    sdl3/platform_lifetime_sdl3_internal.h
    sdl3/pointer_routing_sdl3_internal.h
    sdl3/resize_event_policy_sdl3_internal.h
    sdl3/video_driver_policy_sdl3_internal.h
    sdl3/window_registry_sdl3_internal.h
    sdl3/window_surface_policy_sdl3_internal.h
)

add_library(duct_platform STATIC
    ${DUCT_PLATFORM_SOURCES}
    ${DUCT_PLATFORM_HEADERS}
    ${DUCT_PLATFORM_PRIVATE_HEADERS}
)

find_package(SDL3 CONFIG REQUIRED)

target_include_directories(duct_platform PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_platform PUBLIC cxx_std_20)
target_link_libraries(duct_platform PUBLIC duct_core)
target_link_libraries(duct_platform PRIVATE SDL3::SDL3)
if(WIN32)
    target_link_libraries(duct_platform PRIVATE comctl32 dwmapi)
endif()

duct_set_target_warnings(duct_platform)
duct_target_precompiled_headers(duct_platform)

duct_sources_depend_on_headers(
    SOURCES ${DUCT_PLATFORM_SOURCES}
    HEADERS ${DUCT_PLATFORM_ABI_HEADERS}
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ${DUCT_PLATFORM_SOURCES}
    ${DUCT_PLATFORM_HEADERS}
    ${DUCT_PLATFORM_PRIVATE_HEADERS}
)

add_subdirectory(startup_presentation)
