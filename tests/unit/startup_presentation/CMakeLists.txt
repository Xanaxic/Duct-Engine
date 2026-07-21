set(DUCT_STARTUP_PRESENTATION_TEST_SOURCES
    startup_window_test_support.h
    test_startup_window_animation.cpp
    test_startup_window_layout.cpp
    test_startup_window_model.cpp
)

if(WIN32)
    list(APPEND DUCT_STARTUP_PRESENTATION_TEST_SOURCES
        startup_window_fixture_win32.cpp
        startup_window_fixture_win32.h
        test_startup_window_compositor_win32.cpp
        test_startup_window_win32.cpp
        ${PROJECT_SOURCE_DIR}/resources/windows/editor.manifest
    )
elseif(UNIX AND NOT APPLE)
    list(APPEND DUCT_STARTUP_PRESENTATION_TEST_SOURCES
        test_startup_window_linux.cpp
    )
endif()

duct_add_gtest(duct_test_startup_window_model
    SOURCES ${DUCT_STARTUP_PRESENTATION_TEST_SOURCES}
    LIBS
        duct_startup_presentation
        duct_core
    LABELS "unit;startup;startup_presentation;no_window"
)
