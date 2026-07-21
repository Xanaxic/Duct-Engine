add_subdirectory(rendering)
add_subdirectory(application)
add_subdirectory(tools)
add_subdirectory(asset_to_frame)
add_subdirectory(editor)
add_subdirectory(replication)

if(WIN32)
    add_test(
        NAME duct_test_editor_process_dpi_awareness
        COMMAND $<TARGET_FILE:duct_editor> --diagnose-process-dpi-awareness
    )
    set_tests_properties(duct_test_editor_process_dpi_awareness PROPERTIES
        LABELS "integration;editor_app;startup;no_window"
        PASS_REGULAR_EXPRESSION "editor\\.process_dpi_awareness=per-monitor-v2"
        TIMEOUT 10
    )
endif()
