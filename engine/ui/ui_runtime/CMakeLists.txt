find_package(Python3 QUIET COMPONENTS Interpreter)

add_library(duct_ui_runtime STATIC
    generated/editor_icon_manifest.generated.h
    ui_frame_contract.h
    ui_resource_handles.h
    ui_draw_context.h
    ui_scale_environment.h
    ui_scale_environment.cpp
    ui_user_scale.h
    ui_user_scale.cpp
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
            duct_ui_theme
)

duct_set_target_warnings(duct_ui_runtime)
duct_target_precompiled_headers(duct_ui_runtime)

if(Python3_Interpreter_FOUND)
    add_custom_target(duct_verify_ui_runtime_icon_manifest
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/ui_icon_atlas/build_editor_icon_atlas.py
            --check
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Verifying Duct editor icon manifest is up-to-date"
        VERBATIM)
    add_dependencies(duct_ui_runtime duct_verify_ui_runtime_icon_manifest)
else()
    message(STATUS
        "Python3 not found; Duct editor icon manifest verification is disabled. "
        "Run tools/ui_icon_atlas/build_editor_icon_atlas.py manually after "
        "changing resources/source/design/editor_icons.manifest.json.")
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    generated/editor_icon_manifest.generated.h
    ui_frame_contract.h
    ui_resource_handles.h
    ui_draw_context.h
    ui_scale_environment.h
    ui_scale_environment.cpp
    ui_user_scale.h
    ui_user_scale.cpp
    ui_icon_registry.h
    ui_icon_registry.cpp
    ui_texture_policy.h
    ui_texture_policy.cpp
    ui_runtime.h
    ui_runtime.cpp
)
