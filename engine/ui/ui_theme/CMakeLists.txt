find_package(Python3 QUIET COMPONENTS Interpreter)

add_library(duct_ui_theme STATIC
    generated/editor_icon_roles.generated.h
    ui_theme.h
    ui_theme.cpp
    ui_theme_tokens.h
)

target_include_directories(duct_ui_theme PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_ui_theme PUBLIC cxx_std_20)

target_link_libraries(duct_ui_theme
    PUBLIC duct_core
)

duct_set_target_warnings(duct_ui_theme)
duct_target_precompiled_headers(duct_ui_theme)

if(Python3_Interpreter_FOUND)
    add_custom_target(duct_verify_ui_theme_icon_roles
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/ui_icon_atlas/build_editor_icon_atlas.py
            --check
            --role-namespace duct::ui_theme
            --role-include engine/ui/ui_theme/generated/editor_icon_roles.generated.h
            --output-role-header
                ${PROJECT_SOURCE_DIR}/engine/ui/ui_theme/generated/editor_icon_roles.generated.h
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Verifying Duct UI theme icon roles are up-to-date"
        VERBATIM)
    add_dependencies(duct_ui_theme duct_verify_ui_theme_icon_roles)
else()
    message(STATUS
        "Python3 not found; Duct UI theme icon role verification is disabled. "
        "Run tools/ui_icon_atlas/build_editor_icon_atlas.py manually after "
        "changing resources/source/design/editor_icons.manifest.json.")
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    generated/editor_icon_roles.generated.h
    ui_theme.h
    ui_theme.cpp
    ui_theme_tokens.h
)
