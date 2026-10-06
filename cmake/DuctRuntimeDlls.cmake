function(duct_copy_dxc_runtime target)
    if(NOT WIN32 OR NOT TARGET duct_rhi_d3d12)
        return()
    endif()

    # The package config recreates imported targets when loaded more than once.
    if(NOT TARGET Microsoft::DirectXShaderCompiler)
        find_package(directx-dxc CONFIG REQUIRED)
    endif()

    # The pinned port misspells DXIL's Release location. Both DLLs come from
    # this manifest's installed package; do not resolve them through PATH.
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Microsoft::DirectXShaderCompiler>"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/dxil.dll"
            "$<TARGET_FILE_DIR:${target}>"
        VERBATIM
    )
endfunction()

function(duct_copy_d3d12_agility_runtime target)
    if(NOT WIN32 OR
       NOT TARGET Microsoft::DirectX12-Core OR
       NOT TARGET Microsoft::DirectX12-Layers)
        return()
    endif()

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:${target}>/D3D12"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Microsoft::DirectX12-Core>"
            "$<TARGET_FILE:Microsoft::DirectX12-Layers>"
            "$<TARGET_FILE_DIR:${target}>/D3D12"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endfunction()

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

    duct_copy_d3d12_agility_runtime(${target})
    duct_copy_dxc_runtime(${target})
endfunction()

function(duct_configure_test_runtime_dlls target)
    if(NOT WIN32)
        return()
    endif()

    if(CMAKE_VERSION VERSION_LESS 3.29)
        duct_copy_runtime_dlls(${target})
        return()
    endif()

    duct_copy_d3d12_agility_runtime(${target})
    duct_copy_dxc_runtime(${target})

    set(_duct_test_launcher
        "${CMAKE_COMMAND}"
        "-DDUCT_TEST_RUNTIME_PATH_0=$<TARGET_FILE_DIR:${target}>"
    )

    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        set(_duct_vcpkg_release_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
        set(_duct_vcpkg_debug_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
        set(_duct_vcpkg_config_bin
            "$<IF:$<CONFIG:Debug>,${_duct_vcpkg_debug_bin},${_duct_vcpkg_release_bin}>")
        list(APPEND _duct_test_launcher
            "-DDUCT_TEST_RUNTIME_PATH_1=${_duct_vcpkg_config_bin}")
    endif()

    list(APPEND _duct_test_launcher
        "-P" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/run_with_test_runtime_path.cmake"
        "--"
    )
    set_property(TARGET ${target} PROPERTY TEST_LAUNCHER "${_duct_test_launcher}")
endfunction()
