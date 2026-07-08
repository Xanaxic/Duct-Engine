if(NOT DEFINED DUCT_EXECUTABLE)
    message(FATAL_ERROR "DUCT_EXECUTABLE is required")
endif()

if(NOT DEFINED DUCT_SEARCH_DIR)
    message(FATAL_ERROR "DUCT_SEARCH_DIR is required")
endif()

if(NOT DEFINED DUCT_DEST_DIR)
    message(FATAL_ERROR "DUCT_DEST_DIR is required")
endif()

if(NOT EXISTS "${DUCT_SEARCH_DIR}")
    return()
endif()

if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

cmake_path(SET _duct_search_dir NORMALIZE "${DUCT_SEARCH_DIR}")
cmake_path(SET _duct_dest_dir NORMALIZE "${DUCT_DEST_DIR}")

file(GLOB _duct_dest_runtime_dlls "${DUCT_DEST_DIR}/*.dll")
set(_duct_runtime_scan_libraries)
set(_duct_post_exclude_file_args)
if(_duct_dest_runtime_dlls)
    list(APPEND _duct_runtime_scan_libraries LIBRARIES ${_duct_dest_runtime_dlls})
    list(APPEND _duct_post_exclude_file_args POST_EXCLUDE_FILES ${_duct_dest_runtime_dlls})
endif()

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${DUCT_EXECUTABLE}"
    ${_duct_runtime_scan_libraries}
    DIRECTORIES "${DUCT_SEARCH_DIR}"
    CONFLICTING_DEPENDENCIES_PREFIX _duct_conflicting_deps
    RESOLVED_DEPENDENCIES_VAR _duct_resolved_deps
    UNRESOLVED_DEPENDENCIES_VAR _duct_unresolved_deps
    PRE_EXCLUDE_REGEXES "api-ms-" "ext-ms-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ww]indows[/\\\\][Ss]ystem32[/\\\\]"
    ${_duct_post_exclude_file_args}
)

foreach(_duct_conflict_filename IN LISTS _duct_conflicting_deps_FILENAMES)
    set(_duct_conflict_paths "${_duct_conflicting_deps_${_duct_conflict_filename}}")
    set(_duct_search_candidates)
    set(_duct_has_unexpected_candidate FALSE)

    foreach(_duct_conflict_path IN LISTS _duct_conflict_paths)
        cmake_path(SET _duct_conflict_norm NORMALIZE "${_duct_conflict_path}")
        cmake_path(IS_PREFIX _duct_search_dir "${_duct_conflict_norm}" NORMALIZE
            _duct_in_search_dir)
        cmake_path(IS_PREFIX _duct_dest_dir "${_duct_conflict_norm}" NORMALIZE
            _duct_in_dest_dir)

        if(_duct_in_search_dir)
            list(APPEND _duct_search_candidates "${_duct_conflict_path}")
        elseif(NOT _duct_in_dest_dir)
            set(_duct_has_unexpected_candidate TRUE)
        endif()
    endforeach()

    list(LENGTH _duct_search_candidates _duct_search_candidate_count)
    if(_duct_search_candidate_count EQUAL 1 AND NOT _duct_has_unexpected_candidate)
        list(APPEND _duct_resolved_deps ${_duct_search_candidates})
    else()
        message(FATAL_ERROR
            "Conflicting runtime dependency ${_duct_conflict_filename} for "
            "${DUCT_EXECUTABLE}: ${_duct_conflict_paths}")
    endif()
endforeach()

foreach(_duct_dep IN LISTS _duct_resolved_deps)
    cmake_path(SET _duct_dep_path NORMALIZE "${_duct_dep}")
    cmake_path(IS_PREFIX _duct_search_dir "${_duct_dep_path}" NORMALIZE _duct_in_search_dir)
    cmake_path(GET _duct_dep_path EXTENSION _duct_dep_ext)
    string(TOLOWER "${_duct_dep_ext}" _duct_dep_ext_lower)
    if(_duct_in_search_dir AND _duct_dep_ext_lower STREQUAL ".dll")
        file(COPY "${_duct_dep}" DESTINATION "${DUCT_DEST_DIR}")
    endif()
endforeach()

if(_duct_unresolved_deps)
    message(WARNING
        "Unresolved runtime dependencies for ${DUCT_EXECUTABLE}: "
        "${_duct_unresolved_deps}")
endif()
