add_executable(duct_tests
    test_smoke.cpp
)

target_link_libraries(duct_tests PRIVATE
    duct_core
    duct_platform
    duct_rhi
)

duct_set_target_warnings(duct_tests)

add_test(NAME duct_tests_smoke COMMAND duct_tests)
set_tests_properties(duct_tests_smoke PROPERTIES LABELS unit)

add_executable(duct_test_result
    test_result.cpp
)

target_link_libraries(duct_test_result PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_result)

add_test(NAME duct_test_result COMMAND duct_test_result)
set_tests_properties(duct_test_result PROPERTIES LABELS unit)

add_executable(duct_test_assert
    test_assert.cpp
)

target_link_libraries(duct_test_assert PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_assert)

add_test(NAME duct_test_assert COMMAND duct_test_assert)
set_tests_properties(duct_test_assert PROPERTIES LABELS unit)

add_executable(duct_test_log
    test_log.cpp
)

target_link_libraries(duct_test_log PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_log)

add_test(NAME duct_test_log COMMAND duct_test_log)
set_tests_properties(duct_test_log PROPERTIES LABELS unit)

add_executable(duct_test_vec2
    test_vec2.cpp
)

target_link_libraries(duct_test_vec2 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_vec2)

add_test(NAME duct_test_vec2 COMMAND duct_test_vec2)
set_tests_properties(duct_test_vec2 PROPERTIES LABELS unit)

add_executable(duct_test_vec3
    test_vec3.cpp
)

target_link_libraries(duct_test_vec3 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_vec3)

add_test(NAME duct_test_vec3 COMMAND duct_test_vec3)
set_tests_properties(duct_test_vec3 PROPERTIES LABELS unit)

add_executable(duct_test_vec4
    test_vec4.cpp
)

target_link_libraries(duct_test_vec4 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_vec4)

add_test(NAME duct_test_vec4 COMMAND duct_test_vec4)
set_tests_properties(duct_test_vec4 PROPERTIES LABELS unit)

add_executable(duct_test_math_utils
    test_math_utils.cpp
)

target_link_libraries(duct_test_math_utils PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_math_utils)

add_test(NAME duct_test_math_utils COMMAND duct_test_math_utils)
set_tests_properties(duct_test_math_utils PROPERTIES LABELS unit)

add_executable(duct_test_mat3
    test_mat3.cpp
)

target_link_libraries(duct_test_mat3 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_mat3)

add_test(NAME duct_test_mat3 COMMAND duct_test_mat3)
set_tests_properties(duct_test_mat3 PROPERTIES LABELS unit)

add_executable(duct_test_mat4
    test_mat4.cpp
)

target_link_libraries(duct_test_mat4 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_mat4)

add_test(NAME duct_test_mat4 COMMAND duct_test_mat4)
set_tests_properties(duct_test_mat4 PROPERTIES LABELS unit)

add_executable(duct_test_quat
    test_quat.cpp
)

target_link_libraries(duct_test_quat PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_quat)

add_test(NAME duct_test_quat COMMAND duct_test_quat)
set_tests_properties(duct_test_quat PROPERTIES LABELS unit)

add_executable(duct_test_color
    test_color.cpp
)

target_link_libraries(duct_test_color PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_color)

add_test(NAME duct_test_color COMMAND duct_test_color)
set_tests_properties(duct_test_color PROPERTIES LABELS unit)

add_executable(duct_test_geometry
    test_geometry.cpp
)

target_link_libraries(duct_test_geometry PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_geometry)

add_test(NAME duct_test_geometry COMMAND duct_test_geometry)
set_tests_properties(duct_test_geometry PROPERTIES LABELS unit)

add_executable(duct_test_allocator
    test_allocator.cpp
)

target_link_libraries(duct_test_allocator PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_allocator)

add_test(NAME duct_test_allocator COMMAND duct_test_allocator)
set_tests_properties(duct_test_allocator PROPERTIES LABELS unit)

add_executable(duct_test_cvar
    test_cvar_simple.cpp
)

target_link_libraries(duct_test_cvar PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_cvar)

add_test(NAME duct_test_cvar COMMAND duct_test_cvar)
set_tests_properties(duct_test_cvar PROPERTIES LABELS unit)

add_executable(duct_test_int2
    test_int2.cpp
)

target_link_libraries(duct_test_int2 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_int2)

add_test(NAME duct_test_int2 COMMAND duct_test_int2)
set_tests_properties(duct_test_int2 PROPERTIES LABELS unit)

add_executable(duct_test_int3
    test_int3.cpp
)

target_link_libraries(duct_test_int3 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_int3)

add_test(NAME duct_test_int3 COMMAND duct_test_int3)
set_tests_properties(duct_test_int3 PROPERTIES LABELS unit)

add_executable(duct_test_int4
    test_int4.cpp
)

target_link_libraries(duct_test_int4 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_int4)

add_test(NAME duct_test_int4 COMMAND duct_test_int4)
set_tests_properties(duct_test_int4 PROPERTIES LABELS unit)

add_executable(duct_test_double2
    test_double2.cpp
)

target_link_libraries(duct_test_double2 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_double2)

add_test(NAME duct_test_double2 COMMAND duct_test_double2)
set_tests_properties(duct_test_double2 PROPERTIES LABELS unit)

add_executable(duct_test_double3
    test_double3.cpp
)

target_link_libraries(duct_test_double3 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_double3)

add_test(NAME duct_test_double3 COMMAND duct_test_double3)
set_tests_properties(duct_test_double3 PROPERTIES LABELS unit)

add_executable(duct_test_double4
    test_double4.cpp
)

target_link_libraries(duct_test_double4 PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_double4)

add_test(NAME duct_test_double4 COMMAND duct_test_double4)
set_tests_properties(duct_test_double4 PROPERTIES LABELS unit)
