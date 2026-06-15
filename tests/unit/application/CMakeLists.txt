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

duct_add_gtest(duct_test_simulation_step_publish
    SOURCES test_simulation_step_publish.cpp
    LIBS
        duct_application
        duct_core
    LABELS "unit;application"
)
