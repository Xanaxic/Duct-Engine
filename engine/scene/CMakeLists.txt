add_library(duct_scene STATIC
    scene.cpp
    scene_visibility.h
    transform_utils.h
    transform_utils.cpp
    components/transform.h
    components/transform.cpp
    components/velocity.h
    components/hierarchy.h
    components/light.h
    components/light.cpp
    components/environment.h
    components/environment.cpp
    components/ocean.h
    components/ocean.cpp
    components/reflection_probe.h
    components/reflection_probe.cpp
    components/irradiance_volume.h
    components/irradiance_volume.cpp
    components/mesh_renderer.h
    components/mesh_renderer.cpp
    components/name_tag.h
    components/scene_id.h
    components/scene_unknown_component_store.h
    components/camera_view.h
    components/viewport.h
    systems/compute_world_transforms.h
    systems/compute_world_transforms.cpp
    systems/velocity_integrator.h
    systems/velocity_integrator.cpp
    transform_dirty.h
    transform_dirty.cpp
    scene_world.h
    scene_world.cpp
    scene_groups.h
    scene_groups.cpp
    scene_subtree_snapshot.h
    scene_subtree_snapshot.cpp
    scene_serializer.h
    scene_serializer.cpp
    serialization/asset_reflection_bridge.h
    serialization/scene_component_persistence.h
    serialization/scene_component_persistence.cpp
)

target_include_directories(duct_scene PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_scene PUBLIC
    duct_ecs
    duct_serialization
    duct_resource
)

target_compile_features(duct_scene PUBLIC cxx_std_20)

target_compile_definitions(duct_scene PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_scene)
duct_target_precompiled_headers(duct_scene)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    scene.cpp
    scene_visibility.h
    transform_utils.h
    transform_utils.cpp
    components/transform.h
    components/transform.cpp
    components/velocity.h
    components/hierarchy.h
    components/light.h
    components/light.cpp
    components/environment.h
    components/environment.cpp
    components/ocean.h
    components/ocean.cpp
    components/reflection_probe.h
    components/reflection_probe.cpp
    components/irradiance_volume.h
    components/irradiance_volume.cpp
    components/mesh_renderer.h
    components/mesh_renderer.cpp
    components/name_tag.h
    components/scene_id.h
    components/scene_unknown_component_store.h
    components/camera_view.h
    components/viewport.h
    systems/compute_world_transforms.h
    systems/compute_world_transforms.cpp
    systems/velocity_integrator.h
    systems/velocity_integrator.cpp
    transform_dirty.h
    transform_dirty.cpp
    scene_world.h
    scene_world.cpp
    scene_groups.h
    scene_groups.cpp
    scene_subtree_snapshot.h
    scene_subtree_snapshot.cpp
    scene_serializer.h
    scene_serializer.cpp
    serialization/asset_reflection_bridge.h
    serialization/scene_component_persistence.h
    serialization/scene_component_persistence.cpp
)
