add_executable(duct_editor
    main.cpp
)

if(WIN32)
    target_sources(duct_editor PRIVATE
        ${PROJECT_SOURCE_DIR}/resources/windows/editor.rc
    )
endif()

target_link_libraries(duct_editor PRIVATE
    duct_core
    duct_platform
    duct_rhi
)

target_compile_definitions(duct_editor PRIVATE DUCT_EDITOR)
duct_set_target_warnings(duct_editor)
