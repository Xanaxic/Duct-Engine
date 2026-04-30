add_executable(duct_test_reflection_macros
    test_reflection_macros.cpp
)

target_link_libraries(duct_test_reflection_macros PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_reflection_macros)

add_test(NAME duct_test_reflection_macros COMMAND duct_test_reflection_macros)
set_tests_properties(duct_test_reflection_macros PROPERTIES LABELS unit)

add_executable(duct_test_binary_writer
    test_binary_writer.cpp
)

target_link_libraries(duct_test_binary_writer PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_binary_writer)

add_test(NAME duct_test_binary_writer COMMAND duct_test_binary_writer)
set_tests_properties(duct_test_binary_writer PROPERTIES LABELS unit)

add_executable(duct_test_binary_reader
    test_binary_reader.cpp
)

target_link_libraries(duct_test_binary_reader PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_binary_reader)

add_test(NAME duct_test_binary_reader COMMAND duct_test_binary_reader)
set_tests_properties(duct_test_binary_reader PROPERTIES LABELS unit)

add_executable(duct_test_schema_evolution
    test_schema_evolution.cpp
)

target_link_libraries(duct_test_schema_evolution PRIVATE
    duct_serialization
)

duct_set_target_warnings(duct_test_schema_evolution)

add_test(NAME duct_test_schema_evolution COMMAND duct_test_schema_evolution)
set_tests_properties(duct_test_schema_evolution PROPERTIES LABELS unit)
