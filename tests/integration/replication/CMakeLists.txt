duct_add_gtest(duct_test_replication_e2e
    SOURCES test_replication_e2e.cpp
    LIBS duct_replication
    LABELS "integration;replication"
)
