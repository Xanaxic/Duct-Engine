find_package(EnTT CONFIG REQUIRED)

add_library(duct_ecs STATIC
    ecs.cpp
    world.h
    world.cpp
    system.h
    system.cpp
    scheduler_type_id.h
    scheduler.h
    scheduler.cpp
    simulation_domain.h
    simulation_domain.cpp
    component_traits.h
    ecb.h
    ecb.cpp
    component_inspector_registry.h
    component_inspector_registry.cpp
    component_editor_registry.h
    component_editor_registry.cpp
    # Additional source files added by subsequent tasks
)

target_include_directories(duct_ecs PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_ecs PUBLIC
    duct_core
    EnTT::EnTT
)

target_compile_features(duct_ecs PUBLIC cxx_std_20)

target_compile_definitions(duct_ecs PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_ecs PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_ecs PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_ecs)
duct_target_precompiled_headers(duct_ecs)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ecs.cpp
    world.h
    world.cpp
    system.h
    system.cpp
    scheduler_type_id.h
    scheduler.h
    scheduler.cpp
    simulation_domain.h
    simulation_domain.cpp
    component_traits.h
    ecb.h
    ecb.cpp
    component_inspector_registry.h
    component_inspector_registry.cpp
    component_editor_registry.h
    component_editor_registry.cpp
    # Additional source files added by subsequent tasks
)
