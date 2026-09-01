duct_add_gtest(duct_test_sdl3_event_converter
    SOURCES
        test_sdl3_event_converter.cpp
        test_sdl3_display_snapshot.cpp
        test_sdl3_event_wait.cpp
        test_sdl3_platform_window_registry.cpp
        test_sdl3_pointer_routing.cpp
        test_sdl3_relative_pointer.cpp
        test_sdl3_resize_event_policy.cpp
        test_sdl3_video_driver_policy.cpp
        test_sdl3_window_registry.cpp
        test_sdl3_window_retirement.cpp
        test_sdl3_window_surface_policy.cpp
    LIBS
        duct_platform
    LABELS "unit"
)
