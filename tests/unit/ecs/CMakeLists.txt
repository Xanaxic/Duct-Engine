duct_add_gtest(duct_test_world
    SOURCES test_world.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_component_snapshot
    SOURCES test_component_snapshot.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_component_inspector_registry
    SOURCES test_component_inspector_registry.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_component_editor_registry
    SOURCES test_component_editor_registry.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_system
    SOURCES test_system.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_component_traits
    SOURCES test_component_traits.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_ecb
    SOURCES test_ecb.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_scheduler
    SOURCES test_scheduler.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_simulation_domain
    SOURCES test_simulation_domain.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_scheduler_type_id
    SOURCES test_scheduler_type_id.cpp
    LIBS
    duct_ecs
    LABELS unit
)

duct_add_gtest(duct_test_ecs_serialization
    SOURCES test_ecs_serialization.cpp
    LIBS
    duct_ecs
    duct_serialization
    LABELS unit
)
