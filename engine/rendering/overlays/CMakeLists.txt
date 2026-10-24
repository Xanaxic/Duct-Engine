add_library(duct_render_overlays STATIC
    analytic_grid_overlay.h
    analytic_grid_overlay.cpp
    box_outline_overlay.h
    box_outline_overlay.cpp
    editor_selection_outline.h
    editor_selection_outline.cpp
)

target_include_directories(duct_render_overlays PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_render_overlays PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_render_core
    duct_shader_system
)

target_compile_features(duct_render_overlays PUBLIC cxx_std_20)

target_compile_definitions(duct_render_overlays PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_render_overlays PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_render_overlays PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_render_overlays)
duct_target_precompiled_headers(duct_render_overlays)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    analytic_grid_overlay.h
    analytic_grid_overlay.cpp
    box_outline_overlay.h
    box_outline_overlay.cpp
    editor_selection_outline.h
    editor_selection_outline.cpp
)
