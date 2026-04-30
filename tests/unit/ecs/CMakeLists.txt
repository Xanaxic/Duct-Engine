add_executable(duct_test_world
    test_world.cpp
)

target_link_libraries(duct_test_world PRIVATE
    duct_ecs
)

duct_set_target_warnings(duct_test_world)

add_test(NAME duct_test_world COMMAND duct_test_world)
set_tests_properties(duct_test_world PROPERTIES LABELS unit)

add_executable(duct_test_system
    test_system.cpp
)

target_link_libraries(duct_test_system PRIVATE
    duct_ecs
)

duct_set_target_warnings(duct_test_system)

add_test(NAME duct_test_system COMMAND duct_test_system)
set_tests_properties(duct_test_system PROPERTIES LABELS unit)

add_executable(duct_test_component_traits
    test_component_traits.cpp
)

target_link_libraries(duct_test_component_traits PRIVATE
    duct_ecs
)

duct_set_target_warnings(duct_test_component_traits)

add_test(NAME duct_test_component_traits COMMAND duct_test_component_traits)
set_tests_properties(duct_test_component_traits PROPERTIES LABELS unit)

add_executable(duct_test_ecb
    test_ecb.cpp
)

target_link_libraries(duct_test_ecb PRIVATE
    duct_ecs
)

duct_set_target_warnings(duct_test_ecb)

add_test(NAME duct_test_ecb COMMAND duct_test_ecb)
set_tests_properties(duct_test_ecb PROPERTIES LABELS unit)

add_executable(duct_test_ecs_serialization
    test_ecs_serialization.cpp
)

target_link_libraries(duct_test_ecs_serialization PRIVATE
    duct_ecs
    duct_serialization
)

duct_set_target_warnings(duct_test_ecs_serialization)

add_test(NAME duct_test_ecs_serialization COMMAND duct_test_ecs_serialization)
set_tests_properties(duct_test_ecs_serialization PROPERTIES LABELS unit)
