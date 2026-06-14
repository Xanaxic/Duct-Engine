add_library(duct_serialization STATIC
    serialization.cpp
    reflection_macros.h
    reflection_registry.h
    reflection_registry.cpp
    serialization_enum_utils.h
    serialization_schema.h
    serialization_schema.cpp
    binary_writer.h
    binary_writer.cpp
    binary_reader.h
    binary_reader.cpp
    # Additional source files added by subsequent tasks
)

target_include_directories(duct_serialization PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_serialization PUBLIC
    duct_core
)

target_compile_features(duct_serialization PUBLIC cxx_std_20)

target_compile_definitions(duct_serialization PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_serialization PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_serialization PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_serialization)
duct_target_precompiled_headers(duct_serialization)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    serialization.cpp
    reflection_macros.h
    reflection_registry.h
    reflection_registry.cpp
    serialization_enum_utils.h
    serialization_schema.h
    serialization_schema.cpp
    binary_writer.h
    binary_writer.cpp
    binary_reader.h
    binary_reader.cpp
    # Additional source files added by subsequent tasks
)
