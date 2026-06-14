add_library(duct_networking STATIC
    network_ids.h
    networking.h
    packet_writer.h
    packet_writer.cpp
    packet_reader.h
    packet_reader.cpp
    loopback_transport.h
    loopback_transport.cpp
)

target_include_directories(duct_networking PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_networking PUBLIC
    duct_core
)

target_compile_features(duct_networking PUBLIC cxx_std_20)

target_compile_definitions(duct_networking PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_networking PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_networking PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_networking)
duct_target_precompiled_headers(duct_networking)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    network_ids.h
    networking.h
    packet_writer.h
    packet_writer.cpp
    packet_reader.h
    packet_reader.cpp
    loopback_transport.h
    loopback_transport.cpp
)
