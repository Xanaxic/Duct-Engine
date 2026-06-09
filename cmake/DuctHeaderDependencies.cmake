# Explicit source-to-header dependencies for generator/toolchain combinations
# whose compiler-emitted dependency scanning is not reliable enough.

function(duct_sources_depend_on_headers)
    set(options)
    set(one_value_args)
    set(multi_value_args SOURCES HEADERS)
    cmake_parse_arguments(DUCT_DEPS "${options}" "${one_value_args}" "${multi_value_args}"
        ${ARGN})

    if(NOT DUCT_DEPS_SOURCES)
        message(FATAL_ERROR "duct_sources_depend_on_headers() requires SOURCES")
    endif()

    if(NOT DUCT_DEPS_HEADERS)
        message(FATAL_ERROR "duct_sources_depend_on_headers() requires HEADERS")
    endif()

    foreach(source_file IN LISTS DUCT_DEPS_SOURCES)
        if(source_file MATCHES "\\.(c|cc|cpp|cxx|m|mm)$")
            set_property(SOURCE "${source_file}" APPEND PROPERTY OBJECT_DEPENDS
                ${DUCT_DEPS_HEADERS})
        endif()
    endforeach()
endfunction()
