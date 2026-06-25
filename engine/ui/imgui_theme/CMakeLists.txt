find_package(imgui CONFIG REQUIRED)

add_library(duct_imgui_theme STATIC
    generated/editor_icon_roles.generated.h
    imgui_theme.h
    imgui_theme.cpp
    imgui_theme_tokens.h
)

target_include_directories(duct_imgui_theme PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_imgui_theme PUBLIC cxx_std_20)

target_link_libraries(duct_imgui_theme
    PUBLIC  duct_core
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_imgui_theme)
duct_target_precompiled_headers(duct_imgui_theme)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    generated/editor_icon_roles.generated.h
    imgui_theme.h
    imgui_theme.cpp
    imgui_theme_tokens.h
)
