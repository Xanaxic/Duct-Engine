add_executable(duct_test_scene_components
    test_scene_components.cpp
)

target_link_libraries(duct_test_scene_components PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_components)

add_test(NAME duct_test_scene_components COMMAND duct_test_scene_components)
set_tests_properties(duct_test_scene_components PROPERTIES LABELS unit)

add_executable(duct_test_scene_compute_world_transforms
    test_compute_world_transforms.cpp
)

target_link_libraries(duct_test_scene_compute_world_transforms PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_compute_world_transforms)

add_test(NAME duct_test_scene_compute_world_transforms COMMAND duct_test_scene_compute_world_transforms)
set_tests_properties(duct_test_scene_compute_world_transforms PROPERTIES LABELS unit)

add_executable(duct_test_scene_world
    test_scene_world.cpp
)

target_link_libraries(duct_test_scene_world PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_world)

add_test(NAME duct_test_scene_world COMMAND duct_test_scene_world)
set_tests_properties(duct_test_scene_world PROPERTIES LABELS unit)

add_executable(duct_test_scene_serializer
    test_scene_serializer.cpp
)

target_link_libraries(duct_test_scene_serializer PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_serializer)

add_test(NAME duct_test_scene_serializer COMMAND duct_test_scene_serializer)
set_tests_properties(duct_test_scene_serializer PROPERTIES LABELS unit)

add_executable(duct_test_mesh_renderer_component
    test_mesh_renderer_component.cpp
)

target_link_libraries(duct_test_mesh_renderer_component PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_mesh_renderer_component)

add_test(NAME duct_test_mesh_renderer_component COMMAND duct_test_mesh_renderer_component)
set_tests_properties(duct_test_mesh_renderer_component PROPERTIES LABELS unit)

add_executable(duct_test_mesh_renderer_serialization
    test_mesh_renderer_serialization.cpp
)

target_link_libraries(duct_test_mesh_renderer_serialization PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_mesh_renderer_serialization)

add_test(NAME duct_test_mesh_renderer_serialization COMMAND duct_test_mesh_renderer_serialization)
set_tests_properties(duct_test_mesh_renderer_serialization PROPERTIES LABELS unit)
