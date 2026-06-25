find_package(imgui CONFIG REQUIRED)

add_library(duct_dgui STATIC
    dgui_context.h
    dgui_context.cpp
    dgui_draw.h
    dgui_draw.cpp
    dgui_effects.h
    dgui_effects.cpp
    dgui_frame_stats.h
    dgui_frame_stats.cpp
    dgui_layout.h
    dgui_layout.cpp
    dgui_style.h
    dgui_style.cpp
    dgui_virtual_list.h
    dgui_virtual_list.cpp
    dgui_visual_budget.h
    dgui_visual_budget.cpp
    dgui_widgets.h
    dgui_widgets.cpp
)

target_include_directories(duct_dgui PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_dgui PUBLIC cxx_std_20)

target_link_libraries(duct_dgui
    PUBLIC  duct_core
            duct_imgui_theme
            duct_ui_runtime
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_dgui)
duct_target_precompiled_headers(duct_dgui)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    dgui_context.h
    dgui_context.cpp
    dgui_draw.h
    dgui_draw.cpp
    dgui_effects.h
    dgui_effects.cpp
    dgui_frame_stats.h
    dgui_frame_stats.cpp
    dgui_layout.h
    dgui_layout.cpp
    dgui_style.h
    dgui_style.cpp
    dgui_virtual_list.h
    dgui_virtual_list.cpp
    dgui_visual_budget.h
    dgui_visual_budget.cpp
    dgui_widgets.h
    dgui_widgets.cpp
)
