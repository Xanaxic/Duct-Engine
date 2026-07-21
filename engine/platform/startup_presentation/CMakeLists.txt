set(DUCT_STARTUP_PRESENTATION_SOURCES
    startup_window_animation.cpp
    startup_window.cpp
    startup_window_layout.cpp
)

if(WIN32)
    list(APPEND DUCT_STARTUP_PRESENTATION_SOURCES
        win32/startup_window_compositor_win32.cpp
        win32/startup_window_image_win32.cpp
        win32/startup_window_monitor_win32.cpp
        win32/startup_window_text_win32.cpp
        win32/startup_window_thread_win32.cpp
        win32/startup_window_win32.cpp
    )
elseif(UNIX AND NOT APPLE)
    list(APPEND DUCT_STARTUP_PRESENTATION_SOURCES
        linux/startup_window_linux.cpp
    )
endif()

set(DUCT_STARTUP_PRESENTATION_HEADERS
    startup_window.h
)

set(DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS
    startup_window_animation.h
    startup_window_internal.h
    startup_window_layout.h
)

if(WIN32)
    list(APPEND DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS
        win32/startup_window_compositor_win32.h
        win32/startup_window_image_win32.h
        win32/startup_window_monitor_win32.h
        win32/startup_window_text_win32.h
        win32/startup_window_win32_internal.h
    )
endif()

add_library(duct_startup_presentation STATIC
    ${DUCT_STARTUP_PRESENTATION_SOURCES}
    ${DUCT_STARTUP_PRESENTATION_HEADERS}
    ${DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS}
)

target_include_directories(duct_startup_presentation PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_startup_presentation PUBLIC cxx_std_20)
target_link_libraries(duct_startup_presentation PUBLIC duct_core)

if(WIN32)
    target_compile_definitions(duct_startup_presentation PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
    )
    target_link_libraries(duct_startup_presentation PRIVATE
        d2d1
        dwrite
        ole32
        user32
        windowscodecs
    )
endif()

duct_set_target_warnings(duct_startup_presentation)
duct_target_precompiled_headers(duct_startup_presentation)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ${DUCT_STARTUP_PRESENTATION_SOURCES}
    ${DUCT_STARTUP_PRESENTATION_HEADERS}
    ${DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS}
)
