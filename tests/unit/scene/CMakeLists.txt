duct_add_gtest(duct_test_scene_components
    SOURCES test_scene_components.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_directional_light_component
    SOURCES test_directional_light_component.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_environment_component
    SOURCES test_environment_component.cpp test_reflection_probe_component.cpp test_irradiance_volume_component.cpp
    LIBS
    duct_scene
    LABELS "unit;asset-identity"
)

duct_add_gtest(duct_test_scene_compute_world_transforms
    SOURCES test_compute_world_transforms.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_scene_world
    SOURCES test_scene_world.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_scene_subtree_snapshot
    SOURCES test_scene_subtree_snapshot.cpp
    LIBS
    duct_scene
    duct_camera
    LABELS "unit;ecs;persistence"
)

duct_add_gtest(duct_test_scene_unknown_component_store
    SOURCES test_scene_unknown_component_store.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_scene_hierarchy_order
    SOURCES test_scene_hierarchy_order.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_ocean_component
    SOURCES test_ocean_component.cpp
    LIBS duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_scene_serializer
    SOURCES test_scene_serializer.cpp
    LIBS
    duct_scene
    duct_camera
    LABELS "unit;persistence;asset-identity"
)

target_compile_definitions(duct_test_scene_serializer PRIVATE
    DUCT_SCENE_COMPAT_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/scene_compat/v5"
)

duct_add_gtest(duct_test_mesh_renderer_component
    SOURCES test_mesh_renderer_component.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_mesh_renderer_serialization
    SOURCES test_mesh_renderer_serialization.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_velocity_component
    SOURCES test_velocity_component.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_transform_dirty
    SOURCES test_transform_dirty.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_velocity_integrator
    SOURCES test_velocity_integrator.cpp
    LIBS
    duct_scene
    LABELS unit
)

duct_add_gtest(duct_test_dual_domain_handoff
    SOURCES test_dual_domain_handoff.cpp
    LIBS
    duct_scene
    LABELS "unit;ecs"
)
