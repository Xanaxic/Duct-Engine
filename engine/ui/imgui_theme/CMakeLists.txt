find_package(imgui CONFIG REQUIRED)
find_package(Python3 QUIET COMPONENTS Interpreter)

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

if(Python3_Interpreter_FOUND)
    add_custom_target(duct_verify_editor_icon_atlas
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/ui_icon_atlas/build_editor_icon_atlas.py
            --check
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Verifying editor icon atlas generated outputs are up-to-date"
        VERBATIM)
    add_dependencies(duct_imgui_theme duct_verify_editor_icon_atlas)
else()
    message(STATUS
        "Python3 not found; editor icon atlas verification is disabled. "
        "Run tools/ui_icon_atlas/build_editor_icon_atlas.py manually after "
        "changing resources/source/ui/icons/editor_icons.manifest.json.")
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    generated/editor_icon_roles.generated.h
    imgui_theme.h
    imgui_theme.cpp
    imgui_theme_tokens.h
)
