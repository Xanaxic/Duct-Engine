duct_add_gtest(duct_test_timer
    SOURCES test_timer.cpp
    LIBS
    duct_platform
    LABELS unit
)

duct_add_gtest(duct_test_platform_types
    SOURCES test_platform_types.cpp
    LIBS
    duct_platform
    LABELS unit
)

duct_add_gtest(duct_test_window_id
    SOURCES test_window_id.cpp
    LIBS
    duct_platform
    LABELS unit
)

duct_add_gtest(duct_test_native_dialog
    SOURCES test_native_dialog.cpp
    LIBS
    duct_platform
    LABELS unit
)

duct_add_gtest(duct_test_event_queue
    SOURCES test_event_queue.cpp
    LIBS
    duct_platform
    LABELS unit
)

duct_add_gtest(duct_test_input_snapshot
    SOURCES test_input_snapshot.cpp
    LIBS
    duct_platform
    LABELS unit
)
