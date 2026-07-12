function(duct_require_direct_public_dependency target dependency)
    get_target_property(_interface_links ${target} INTERFACE_LINK_LIBRARIES)
    if(NOT _interface_links)
        message(FATAL_ERROR
            "${target} has no INTERFACE_LINK_LIBRARIES; public headers require ${dependency}")
    endif()

    list(FIND _interface_links "${dependency}" _dependency_index)
    if(_dependency_index EQUAL -1)
        message(FATAL_ERROR
            "${target} must publish ${dependency} as a direct PUBLIC usage requirement; "
            "PRIVATE/LINK_ONLY propagation is not accepted")
    endif()
endfunction()

duct_require_direct_public_dependency(duct_editor_widgets duct_dgui)
duct_require_direct_public_dependency(duct_editor_surfaces duct_dgui)
duct_require_direct_public_dependency(duct_editor_framework duct_dgui)

function(duct_add_ui_public_consumer target source dependency)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE ${dependency})
    duct_configure_test_runtime_dlls(${target})
    duct_add_runtime_test(${target} ${target})
    set_tests_properties(${target} PROPERTIES LABELS "unit;build-contract")
endfunction()

duct_add_ui_public_consumer(
    duct_test_editor_widgets_public_consumer
    editor_widgets_public_consumer.cpp
    duct_editor_widgets
)

duct_add_ui_public_consumer(
    duct_test_editor_surfaces_public_consumer
    editor_surfaces_public_consumer.cpp
    duct_editor_surfaces
)

duct_add_ui_public_consumer(
    duct_test_editor_framework_public_consumer
    editor_framework_public_consumer.cpp
    duct_editor_framework
)
