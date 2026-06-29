add_executable(duct_runtime
    main.cpp
)

if(WIN32)
    target_sources(duct_runtime PRIVATE
        ${PROJECT_SOURCE_DIR}/resources/windows/runtime.rc
    )
endif()

target_link_libraries(duct_runtime PRIVATE
    duct_application
)

target_compile_definitions(duct_runtime PRIVATE DUCT_RUNTIME)
duct_set_target_warnings(duct_runtime)
duct_copy_runtime_dlls(duct_runtime)
