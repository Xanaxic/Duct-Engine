add_library(duct_replication STATIC
    replication.h
    replication.cpp
    replication_component_set.h
    replication_component_set.cpp
    replication_schema.h
    replication_schema.cpp
    replication_value_codec.h
    replication_value_codec.cpp
    replication_wire.h
    replication_wire.cpp
    replication_id_map.h
    replication_id_map.cpp
    announce.h
    announce.cpp
    snapshot.h
    snapshot.cpp
    capture.h
    capture.cpp
    apply.h
    apply.cpp
    replication_system.h
    replication_system.cpp
)

target_include_directories(duct_replication PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_replication PUBLIC
    duct_core
    duct_ecs
    duct_scene
    duct_networking
)

target_compile_features(duct_replication PUBLIC cxx_std_20)

target_compile_definitions(duct_replication PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_replication PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_replication PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_replication)
duct_target_precompiled_headers(duct_replication)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    replication.h
    replication.cpp
    replication_component_set.h
    replication_component_set.cpp
    replication_schema.h
    replication_schema.cpp
    replication_value_codec.h
    replication_value_codec.cpp
    replication_wire.h
    replication_wire.cpp
    replication_id_map.h
    replication_id_map.cpp
    announce.h
    announce.cpp
    snapshot.h
    snapshot.cpp
    capture.h
    capture.cpp
    apply.h
    apply.cpp
    replication_system.h
    replication_system.cpp
)
