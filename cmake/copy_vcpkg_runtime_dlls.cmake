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

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${DUCT_EXECUTABLE}"
    DIRECTORIES "${DUCT_SEARCH_DIR}"
    RESOLVED_DEPENDENCIES_VAR _duct_resolved_deps
    UNRESOLVED_DEPENDENCIES_VAR _duct_unresolved_deps
    PRE_EXCLUDE_REGEXES "api-ms-" "ext-ms-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ww]indows[/\\\\][Ss]ystem32[/\\\\]"
)

file(TO_CMAKE_PATH "${DUCT_SEARCH_DIR}" _duct_search_dir)
foreach(_duct_dep IN LISTS _duct_resolved_deps)
    file(TO_CMAKE_PATH "${_duct_dep}" _duct_dep_path)
    if(_duct_dep_path MATCHES "^${_duct_search_dir}/.*\\.dll$")
        file(COPY "${_duct_dep}" DESTINATION "${DUCT_DEST_DIR}")
    endif()
endforeach()

if(_duct_unresolved_deps)
    message(WARNING
        "Unresolved runtime dependencies for ${DUCT_EXECUTABLE}: "
        "${_duct_unresolved_deps}")
endif()
