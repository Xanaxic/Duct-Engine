function(duct_copy_runtime_dlls target)
    if(NOT WIN32)
        return()
    endif()

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:${target}>
            $<TARGET_FILE_DIR:${target}>
        COMMAND_EXPAND_LISTS
    )

    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        set(_duct_vcpkg_release_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
        set(_duct_vcpkg_debug_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
        set(_duct_vcpkg_config_bin
            "$<IF:$<CONFIG:Debug>,${_duct_vcpkg_debug_bin},${_duct_vcpkg_release_bin}>")
        set(_duct_runtime_dependency_tool_args)
        if(DEFINED DUCT_RUNTIME_DEPENDENCIES_TOOL AND
           DEFINED DUCT_RUNTIME_DEPENDENCIES_COMMAND)
            list(APPEND _duct_runtime_dependency_tool_args
                -D "CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL=${DUCT_RUNTIME_DEPENDENCIES_TOOL}"
                -D "CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND=${DUCT_RUNTIME_DEPENDENCIES_COMMAND}")
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                ${_duct_runtime_dependency_tool_args}
                -D "DUCT_EXECUTABLE=$<TARGET_FILE:${target}>"
                -D "DUCT_SEARCH_DIR=${_duct_vcpkg_config_bin}"
                -D "DUCT_DEST_DIR=$<TARGET_FILE_DIR:${target}>"
                -P "${PROJECT_SOURCE_DIR}/cmake/copy_vcpkg_runtime_dlls.cmake"
        )
    endif()
endfunction()
