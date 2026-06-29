set(_duct_runtime_paths)
set(_duct_path_index 0)
while(DEFINED DUCT_TEST_RUNTIME_PATH_${_duct_path_index})
    set(_duct_path_var "DUCT_TEST_RUNTIME_PATH_${_duct_path_index}")
    if(NOT "${${_duct_path_var}}" STREQUAL "")
        list(APPEND _duct_runtime_paths "${${_duct_path_var}}")
    endif()
    math(EXPR _duct_path_index "${_duct_path_index} + 1")
endwhile()

if(_duct_runtime_paths)
    if(WIN32)
        list(JOIN _duct_runtime_paths ";" _duct_runtime_path_native)
        set(_duct_path_separator ";")
    else()
        list(JOIN _duct_runtime_paths ":" _duct_runtime_path_native)
        set(_duct_path_separator ":")
    endif()

    if(DEFINED ENV{PATH} AND NOT "$ENV{PATH}" STREQUAL "")
        set(ENV{PATH} "${_duct_runtime_path_native}${_duct_path_separator}$ENV{PATH}")
    else()
        set(ENV{PATH} "${_duct_runtime_path_native}")
    endif()
endif()

set(_duct_command)
set(_duct_collect_command OFF)
math(EXPR _duct_last_arg "${CMAKE_ARGC} - 1")
foreach(_duct_arg_index RANGE 0 ${_duct_last_arg})
    if(_duct_collect_command)
        list(APPEND _duct_command "${CMAKE_ARGV${_duct_arg_index}}")
    elseif("${CMAKE_ARGV${_duct_arg_index}}" STREQUAL "--")
        set(_duct_collect_command ON)
    endif()
endforeach()

if(NOT _duct_command)
    message(FATAL_ERROR "run_with_test_runtime_path.cmake requires a command after --")
endif()

execute_process(
    COMMAND ${_duct_command}
    RESULT_VARIABLE _duct_result
)

if(NOT _duct_result EQUAL 0)
    message(FATAL_ERROR "test launcher command failed with exit code ${_duct_result}")
endif()
