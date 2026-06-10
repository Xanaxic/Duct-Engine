duct_add_gtest(duct_test_render_path_factory
    SOURCES test_render_path_factory.cpp
    LIBS
        duct_application
        duct_core
    LABELS "unit;application"
)

duct_add_gtest(duct_test_event_routing
    SOURCES test_event_routing.cpp
    LIBS
        duct_application
        duct_platform
        duct_core
    LABELS "unit;application"
)

duct_add_gtest(duct_test_fixed_step_accumulator
    SOURCES test_fixed_step_accumulator.cpp
    LIBS
        duct_application
        duct_core
    LABELS "unit;application"
)
