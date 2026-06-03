add_executable(duct_test_reflection_macros
    test_reflection_macros.cpp
)

target_link_libraries(duct_test_reflection_macros PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_reflection_macros)

add_test(NAME duct_test_reflection_macros COMMAND duct_test_reflection_macros)
set_tests_properties(duct_test_reflection_macros PROPERTIES LABELS "unit;persistence")

add_executable(duct_test_binary_writer
    test_binary_writer.cpp
)

target_link_libraries(duct_test_binary_writer PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_binary_writer)

add_test(NAME duct_test_binary_writer COMMAND duct_test_binary_writer)
set_tests_properties(duct_test_binary_writer PROPERTIES LABELS "unit;persistence")

add_executable(duct_test_binary_reader
    test_binary_reader.cpp
)

target_link_libraries(duct_test_binary_reader PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_binary_reader)

add_test(NAME duct_test_binary_reader COMMAND duct_test_binary_reader)
set_tests_properties(duct_test_binary_reader PROPERTIES LABELS "unit;persistence")

add_executable(duct_test_schema_evolution
    test_schema_evolution.cpp
)

target_link_libraries(duct_test_schema_evolution PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_schema_evolution)

add_test(NAME duct_test_schema_evolution COMMAND duct_test_schema_evolution)
set_tests_properties(duct_test_schema_evolution PROPERTIES LABELS "unit;persistence")

# A2: CRC-32 checksum integrity and binary format version enforcement tests.
add_executable(duct_test_checksum_and_version
    test_checksum_and_version.cpp
)

target_link_libraries(duct_test_checksum_and_version PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_checksum_and_version)

add_test(NAME duct_test_checksum_and_version COMMAND duct_test_checksum_and_version)
set_tests_properties(duct_test_checksum_and_version PROPERTIES LABELS "unit;persistence")

# A1: Compile-time type-name stability checks + runtime golden-bytes hash test.
# Links duct_scene to access the known persisted types (Transform, MeshRenderer).
add_executable(duct_test_type_name_stability
    test_type_name_stability.cpp
)

target_link_libraries(duct_test_type_name_stability PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_type_name_stability)

add_test(NAME duct_test_type_name_stability COMMAND duct_test_type_name_stability)
set_tests_properties(duct_test_type_name_stability PROPERTIES LABELS "unit;persistence")
