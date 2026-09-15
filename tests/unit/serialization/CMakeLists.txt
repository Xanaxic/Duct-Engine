duct_add_gtest(duct_test_reflection_macros
    SOURCES test_reflection_macros.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

# E4-A: enum-property reflection link (PropertyType::Enum + enumHash + macros).
duct_add_gtest(duct_test_enum_reflection
    SOURCES test_enum_reflection.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

duct_add_gtest(duct_test_binary_writer
    SOURCES test_binary_writer.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

duct_add_gtest(duct_test_binary_reader
    SOURCES test_binary_reader.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

target_compile_definitions(duct_test_binary_reader PRIVATE
    DUCT_BINARY_COMPAT_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/binary_compat/v1"
)

duct_add_gtest(duct_test_schema_evolution
    SOURCES test_schema_evolution.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

duct_add_gtest(duct_test_persistent_schema_gate
    SOURCES test_persistent_schema_gate.cpp
    LIBS
    duct_scene
    LABELS "unit;persistence"
)

# A2: CRC-32 checksum integrity and binary format version enforcement tests.
duct_add_gtest(duct_test_checksum_and_version
    SOURCES test_checksum_and_version.cpp
    LIBS
    duct_serialization
    LABELS "unit;persistence"
)

# A1: Compile-time type-name stability checks + runtime golden-bytes hash test.
# Links duct_scene to access the known persisted types (Transform, MeshRenderer).
duct_add_gtest(duct_test_type_name_stability
    SOURCES test_type_name_stability.cpp
    LIBS
    duct_scene
    LABELS "unit;persistence"
)
