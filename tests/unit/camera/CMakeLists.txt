add_executable(duct_test_camera_system
    test_camera_system.cpp
)

target_link_libraries(duct_test_camera_system PRIVATE
    duct_core
    duct_ecs
    duct_scene
    duct_camera
)

duct_set_target_warnings(duct_test_camera_system)

add_test(NAME duct_test_camera_system COMMAND duct_test_camera_system)
set_tests_properties(duct_test_camera_system PROPERTIES LABELS unit)
