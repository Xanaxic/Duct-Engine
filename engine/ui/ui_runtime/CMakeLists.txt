find_package(imgui CONFIG REQUIRED)

add_library(duct_ui_runtime STATIC
    builtin_imgui_font_resolver.h
    builtin_imgui_font_resolver.cpp
    generated/editor_icon_manifest.generated.h
    ui_draw_context.h
    ui_icon_registry.h
    ui_icon_registry.cpp
    ui_texture_policy.h
    ui_texture_policy.cpp
    ui_runtime.h
    ui_runtime.cpp
)

target_include_directories(duct_ui_runtime PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_ui_runtime PUBLIC cxx_std_20)

target_link_libraries(duct_ui_runtime
    PUBLIC  duct_core
            duct_imgui_theme
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_ui_runtime)
duct_target_precompiled_headers(duct_ui_runtime)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    builtin_imgui_font_resolver.h
    builtin_imgui_font_resolver.cpp
    generated/editor_icon_manifest.generated.h
    ui_draw_context.h
    ui_icon_registry.h
    ui_icon_registry.cpp
    ui_texture_policy.h
    ui_texture_policy.cpp
    ui_runtime.h
    ui_runtime.cpp
)
