duct_add_gtest(duct_test_network_ids
    SOURCES test_network_ids.cpp
    LIBS
    duct_core
    duct_networking
    LABELS "unit;networking"
)

duct_add_gtest(duct_test_packet_codec
    SOURCES test_packet_codec.cpp
    LIBS
    duct_core
    duct_networking
    LABELS "unit;networking"
)

duct_add_gtest(duct_test_loopback_transport
    SOURCES test_loopback_transport.cpp
    LIBS
    duct_core
    duct_networking
    LABELS "unit;networking"
)
