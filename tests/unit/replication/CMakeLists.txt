duct_add_gtest(duct_test_replication_schema
    SOURCES test_replication_schema.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_value_codec
    SOURCES test_replication_value_codec.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_wire
    SOURCES test_replication_wire.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_id_map
    SOURCES test_replication_id_map.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_announce
    SOURCES test_announce.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_snapshot
    SOURCES test_snapshot.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_capture_apply
    SOURCES test_capture_apply.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_system
    SOURCES test_replication_system.cpp
    LIBS duct_replication
    LABELS "unit;replication"
)
