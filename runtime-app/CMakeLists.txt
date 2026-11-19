add_executable(duct_runtime
    main.cpp
    runtime_project_scene.cpp
)

if(WIN32)
    target_sources(duct_runtime PRIVATE
        ${PROJECT_SOURCE_DIR}/resources/windows/runtime.rc
        ${PROJECT_SOURCE_DIR}/resources/windows/file_io.manifest
    )
endif()

target_link_libraries(duct_runtime PRIVATE
    duct_application
    duct_asset_manifest_io
    duct_camera
    duct_scene
)

duct_set_target_warnings(duct_runtime)
duct_copy_runtime_dlls(duct_runtime)
