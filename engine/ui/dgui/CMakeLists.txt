find_package(imgui CONFIG REQUIRED)

add_library(duct_dgui STATIC
    dgui_context.h
    dgui_context.cpp
    internal/dgui_context_internal.h
    internal/dgui_native_font.h
    internal/dgui_native_font.cpp
    internal/dgui_native_interaction.h
    internal/dgui_native_interaction.cpp
    internal/dgui_native_style.h
    internal/dgui_native_style.cpp
    dgui_id.h
    dgui_id.cpp
    dgui_frame.h
    dgui_frame.cpp
    dgui_gizmo.h
    dgui_gizmo.cpp
    dgui_color.h
    dgui_color.cpp
    dgui_platform_viewport.h
    dgui_platform_viewport.cpp
    dgui_auxiliary_host_window.h
    dgui_auxiliary_host_window.cpp
    dgui_canvas.h
    dgui_canvas.cpp
    dgui_controls.h
    dgui_controls.cpp
    dgui_dock_topology.h
    dgui_dock_topology.cpp
    dgui_dock_constraints.h
    dgui_dock_constraints.cpp
    dgui_dock_runtime.h
    dgui_dock_runtime.cpp
    dgui_dock_host.h
    dgui_dock_host.cpp
    dgui_dock_pane.h
    dgui_dock_pane.cpp
    dgui_scoped_dock_layout.h
    dgui_scoped_dock_layout.cpp
    internal/dgui_scoped_dock_layout_internal.h
    dgui_dock_layout_service.h
    dgui_dock_layout_service.cpp
    dgui_draw.h
    dgui_draw.cpp
    dgui_frame_stats.h
    dgui_frame_stats.cpp
    dgui_layout.h
    dgui_layout.cpp
    dgui_style.h
    dgui_style.cpp
    dgui_virtual_list.h
    dgui_virtual_list.cpp
    dgui_widgets.h
    dgui_widgets.cpp
    ${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
)

target_include_directories(duct_dgui PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_dgui PUBLIC cxx_std_20)

target_include_directories(duct_dgui PRIVATE
    ${PROJECT_SOURCE_DIR}/extern/imguizmo
)

set_source_files_properties(${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
    PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/wd4244;/wd4245>;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>"
)

target_link_libraries(duct_dgui
    PUBLIC  duct_core
            duct_ui_theme
            duct_ui_runtime
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_dgui)
duct_target_precompiled_headers(duct_dgui)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    dgui_context.h
    dgui_context.cpp
    internal/dgui_context_internal.h
    internal/dgui_native_font.h
    internal/dgui_native_font.cpp
    internal/dgui_native_interaction.h
    internal/dgui_native_interaction.cpp
    internal/dgui_native_style.h
    internal/dgui_native_style.cpp
    dgui_id.h
    dgui_id.cpp
    dgui_frame.h
    dgui_frame.cpp
    dgui_gizmo.h
    dgui_gizmo.cpp
    dgui_color.h
    dgui_color.cpp
    dgui_platform_viewport.h
    dgui_platform_viewport.cpp
    dgui_auxiliary_host_window.h
    dgui_auxiliary_host_window.cpp
    dgui_canvas.h
    dgui_canvas.cpp
    dgui_controls.h
    dgui_controls.cpp
    dgui_dock_topology.h
    dgui_dock_topology.cpp
    dgui_dock_constraints.h
    dgui_dock_constraints.cpp
    dgui_dock_runtime.h
    dgui_dock_runtime.cpp
    dgui_dock_host.h
    dgui_dock_host.cpp
    dgui_dock_pane.h
    dgui_dock_pane.cpp
    dgui_scoped_dock_layout.h
    dgui_scoped_dock_layout.cpp
    internal/dgui_scoped_dock_layout_internal.h
    dgui_dock_layout_service.h
    dgui_dock_layout_service.cpp
    dgui_draw.h
    dgui_draw.cpp
    dgui_frame_stats.h
    dgui_frame_stats.cpp
    dgui_layout.h
    dgui_layout.cpp
    dgui_style.h
    dgui_style.cpp
    dgui_virtual_list.h
    dgui_virtual_list.cpp
    dgui_widgets.h
    dgui_widgets.cpp
)

source_group("extern/imguizmo" FILES
    ${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
)
