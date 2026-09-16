find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_dgui
    SOURCES
        test_dgui_style.cpp
        test_dgui_layout.cpp
        test_dgui_color.cpp
        test_dgui_frame_stats.cpp
        test_dgui_gizmo.cpp
        test_dgui_draw_contracts.cpp
        test_dgui_widgets.cpp
    LIBS
        duct_core
        duct_ui_theme
        duct_ui_runtime
        duct_dgui
        duct_editor_framework
        duct_imgui_backend
        imgui::imgui
    LABELS "unit;dgui"
)

duct_add_gtest(duct_test_dgui_dock_contracts
    SOURCES
        test_dgui_dock_runtime_lifecycle.cpp
        test_dgui_dock_runtime_topology.cpp
        test_dgui_dock_runtime_host_isolation.cpp
        test_dgui_dock_runtime_native_interaction.cpp
        test_dgui_scoped_dock_layout.cpp
        test_dgui_dock_topology.cpp
        test_dgui_platform_viewport.cpp
        test_dgui_auxiliary_host_window.cpp
    LIBS
        duct_core
        duct_ui_runtime
        duct_dgui
        imgui::imgui
    LABELS "unit;dgui"
)
