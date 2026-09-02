add_executable(duct_generate_editor_box
    main.cpp
)

find_package(nlohmann_json CONFIG REQUIRED)

target_include_directories(duct_generate_editor_box PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_generate_editor_box PRIVATE
    duct_core
    duct_resource
    nlohmann_json::nlohmann_json
)

target_compile_features(duct_generate_editor_box PRIVATE cxx_std_20)

target_compile_definitions(duct_generate_editor_box PRIVATE
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_generate_editor_box PRIVATE DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_generate_editor_box PRIVATE DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_generate_editor_box)

set_target_properties(duct_generate_editor_box PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
)
