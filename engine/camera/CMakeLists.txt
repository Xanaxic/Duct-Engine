add_library(duct_camera STATIC
    camera_component.h
    camera_component.cpp
    camera_system.h
    camera_system.cpp
)

target_include_directories(duct_camera PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_camera PUBLIC
    duct_core
    duct_ecs
    duct_serialization
)
target_link_libraries(duct_camera PRIVATE
    duct_scene
)

target_compile_features(duct_camera PUBLIC cxx_std_20)

target_compile_definitions(duct_camera PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_camera PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_camera PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_camera)
duct_target_precompiled_headers(duct_camera)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    camera_component.h
    camera_component.cpp
    camera_system.h
    camera_system.cpp
)
