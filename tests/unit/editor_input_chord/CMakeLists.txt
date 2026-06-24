find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_input_chord
    SOURCES test_editor_input_chord.cpp
    LIBS
        duct_core
        duct_platform
        duct_editor_framework
    LABELS unit
)
