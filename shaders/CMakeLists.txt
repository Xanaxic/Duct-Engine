find_package(Python3 QUIET COMPONENTS Interpreter)
find_program(DUCT_GLSLANG_VALIDATOR glslangValidator)
find_program(DUCT_SPIRV_VAL spirv-val)
find_program(DUCT_SPIRV_DIS spirv-dis)
find_package(directx-dxc CONFIG QUIET)

set(DUCT_SHADER_VALIDATION_MISSING_TOOLS)
if(NOT Python3_Interpreter_FOUND)
    list(APPEND DUCT_SHADER_VALIDATION_MISSING_TOOLS "Python3")
endif()
if(NOT DUCT_GLSLANG_VALIDATOR)
    list(APPEND DUCT_SHADER_VALIDATION_MISSING_TOOLS "glslangValidator")
endif()
if(NOT DUCT_SPIRV_VAL)
    list(APPEND DUCT_SHADER_VALIDATION_MISSING_TOOLS "spirv-val")
endif()
if(NOT DUCT_SPIRV_DIS)
    list(APPEND DUCT_SHADER_VALIDATION_MISSING_TOOLS "spirv-dis")
endif()
if(NOT DIRECTX_DXC_TOOL OR NOT EXISTS "${DIRECTX_DXC_TOOL}")
    list(APPEND DUCT_SHADER_VALIDATION_MISSING_TOOLS "vcpkg directx-dxc")
endif()

if(DUCT_SHADER_VALIDATION_MISSING_TOOLS)
    string(JOIN ", " DUCT_SHADER_VALIDATION_MISSING_TEXT
        ${DUCT_SHADER_VALIDATION_MISSING_TOOLS})
    if(DUCT_REQUIRE_SHADER_VALIDATION_TOOLS)
        message(FATAL_ERROR
            "Shader validation tools are required but missing: "
            "${DUCT_SHADER_VALIDATION_MISSING_TEXT}")
    endif()

    message(STATUS
        "Shader validation tools missing: ${DUCT_SHADER_VALIDATION_MISSING_TEXT}. "
        "The duct_validate_shaders target will fail until the tools are installed.")

    add_custom_target(duct_validate_shaders
        COMMAND ${CMAKE_COMMAND} -E echo
            "Shader validation tools missing: ${DUCT_SHADER_VALIDATION_MISSING_TEXT}"
        COMMAND ${CMAKE_COMMAND} -E false
        VERBATIM)

    if(DUCT_ENABLE_TESTS)
        add_test(NAME duct_validate_shaders
            COMMAND ${CMAKE_COMMAND} -E echo
                "Shader validation disabled: ${DUCT_SHADER_VALIDATION_MISSING_TEXT}")
        set_tests_properties(duct_validate_shaders PROPERTIES
            LABELS "unit;tools"
            DISABLED TRUE)
    endif()
else()
    set(DUCT_SHADER_VALIDATION_COMMAND
        ${Python3_EXECUTABLE}
        ${PROJECT_SOURCE_DIR}/tools/validate_shaders.py
        --root ${PROJECT_SOURCE_DIR}
        --build-dir ${CMAKE_BINARY_DIR}/shader-validation
        --glslang ${DUCT_GLSLANG_VALIDATOR}
        --spirv-val ${DUCT_SPIRV_VAL}
        --spirv-dis ${DUCT_SPIRV_DIS}
        --dxc ${DIRECTX_DXC_TOOL})

    add_custom_target(duct_validate_shaders
        COMMAND ${DUCT_SHADER_VALIDATION_COMMAND}
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Validating committed SPIR-V shaders"
        VERBATIM)

    if(DUCT_ENABLE_TESTS)
        add_test(NAME duct_validate_shaders
            COMMAND ${DUCT_SHADER_VALIDATION_COMMAND})
        set_tests_properties(duct_validate_shaders PROPERTIES
            LABELS "unit;tools")
    endif()
endif()
