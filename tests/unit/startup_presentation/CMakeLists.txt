duct_add_gtest(duct_test_startup_window_model
    SOURCES test_startup_window_model.cpp
    LIBS
        duct_startup_presentation
        duct_core
    LABELS "unit;startup;startup_presentation"
)
