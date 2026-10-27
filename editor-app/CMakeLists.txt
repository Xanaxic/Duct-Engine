add_subdirectory(app)

add_executable(duct_editor
    main.cpp
)

if(WIN32)
    target_sources(duct_editor PRIVATE
        ${PROJECT_SOURCE_DIR}/resources/windows/editor.rc
        ${PROJECT_SOURCE_DIR}/resources/windows/editor.manifest
        ${PROJECT_SOURCE_DIR}/resources/windows/file_io.manifest
    )
endif()

# duct_editor links ONLY through duct_editor_app (L12).  Do NOT add
# duct_core, duct_platform, or duct_rhi here — they are reachable
# transitively and keeping them absent enforces the layer boundary.
target_link_libraries(duct_editor PRIVATE
    duct_editor_app
)

duct_set_target_warnings(duct_editor)
duct_copy_runtime_dlls(duct_editor)
