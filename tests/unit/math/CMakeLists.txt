add_executable(duct_test_vec2
    test_vec2.cpp
)

target_link_libraries(duct_test_vec2 PRIVATE duct_core)
duct_set_target_warnings(duct_test_vec2)
add_test(NAME duct_test_vec2 COMMAND duct_test_vec2)
set_tests_properties(duct_test_vec2 PROPERTIES LABELS unit)

add_executable(duct_test_vec3
    test_vec3.cpp
)

target_link_libraries(duct_test_vec3 PRIVATE duct_core)
duct_set_target_warnings(duct_test_vec3)
add_test(NAME duct_test_vec3 COMMAND duct_test_vec3)
set_tests_properties(duct_test_vec3 PROPERTIES LABELS unit)

add_executable(duct_test_vec4
    test_vec4.cpp
)

target_link_libraries(duct_test_vec4 PRIVATE duct_core)
duct_set_target_warnings(duct_test_vec4)
add_test(NAME duct_test_vec4 COMMAND duct_test_vec4)
set_tests_properties(duct_test_vec4 PROPERTIES LABELS unit)

add_executable(duct_test_math_utils
    test_math_utils.cpp
)

target_link_libraries(duct_test_math_utils PRIVATE duct_core)
duct_set_target_warnings(duct_test_math_utils)
add_test(NAME duct_test_math_utils COMMAND duct_test_math_utils)
set_tests_properties(duct_test_math_utils PROPERTIES LABELS unit)

add_executable(duct_test_mat3
    test_mat3.cpp
)

target_link_libraries(duct_test_mat3 PRIVATE duct_core)
duct_set_target_warnings(duct_test_mat3)
add_test(NAME duct_test_mat3 COMMAND duct_test_mat3)
set_tests_properties(duct_test_mat3 PROPERTIES LABELS unit)

add_executable(duct_test_mat4
    test_mat4.cpp
)

target_link_libraries(duct_test_mat4 PRIVATE duct_core)
duct_set_target_warnings(duct_test_mat4)
add_test(NAME duct_test_mat4 COMMAND duct_test_mat4)
set_tests_properties(duct_test_mat4 PROPERTIES LABELS unit)

add_executable(duct_test_quat
    test_quat.cpp
)

target_link_libraries(duct_test_quat PRIVATE duct_core)
duct_set_target_warnings(duct_test_quat)
add_test(NAME duct_test_quat COMMAND duct_test_quat)
set_tests_properties(duct_test_quat PROPERTIES LABELS unit)

add_executable(duct_test_color
    test_color.cpp
)

target_link_libraries(duct_test_color PRIVATE duct_core)
duct_set_target_warnings(duct_test_color)
add_test(NAME duct_test_color COMMAND duct_test_color)
set_tests_properties(duct_test_color PROPERTIES LABELS unit)

add_executable(duct_test_geometry
    test_geometry.cpp
)

target_link_libraries(duct_test_geometry PRIVATE duct_core)
duct_set_target_warnings(duct_test_geometry)
add_test(NAME duct_test_geometry COMMAND duct_test_geometry)
set_tests_properties(duct_test_geometry PROPERTIES LABELS unit)

add_executable(duct_test_int2
    test_int2.cpp
)

target_link_libraries(duct_test_int2 PRIVATE duct_core)
duct_set_target_warnings(duct_test_int2)
add_test(NAME duct_test_int2 COMMAND duct_test_int2)
set_tests_properties(duct_test_int2 PROPERTIES LABELS unit)

add_executable(duct_test_int3
    test_int3.cpp
)

target_link_libraries(duct_test_int3 PRIVATE duct_core)
duct_set_target_warnings(duct_test_int3)
add_test(NAME duct_test_int3 COMMAND duct_test_int3)
set_tests_properties(duct_test_int3 PROPERTIES LABELS unit)

add_executable(duct_test_int4
    test_int4.cpp
)

target_link_libraries(duct_test_int4 PRIVATE duct_core)
duct_set_target_warnings(duct_test_int4)
add_test(NAME duct_test_int4 COMMAND duct_test_int4)
set_tests_properties(duct_test_int4 PROPERTIES LABELS unit)

add_executable(duct_test_double2
    test_double2.cpp
)

target_link_libraries(duct_test_double2 PRIVATE duct_core)
duct_set_target_warnings(duct_test_double2)
add_test(NAME duct_test_double2 COMMAND duct_test_double2)
set_tests_properties(duct_test_double2 PROPERTIES LABELS unit)

add_executable(duct_test_double3
    test_double3.cpp
)

target_link_libraries(duct_test_double3 PRIVATE duct_core)
duct_set_target_warnings(duct_test_double3)
add_test(NAME duct_test_double3 COMMAND duct_test_double3)
set_tests_properties(duct_test_double3 PROPERTIES LABELS unit)

add_executable(duct_test_double4
    test_double4.cpp
)

target_link_libraries(duct_test_double4 PRIVATE duct_core)
duct_set_target_warnings(duct_test_double4)
add_test(NAME duct_test_double4 COMMAND duct_test_double4)
set_tests_properties(duct_test_double4 PROPERTIES LABELS unit)

add_executable(duct_test_dual_quat
    test_dual_quat.cpp
)

target_link_libraries(duct_test_dual_quat PRIVATE duct_core)
duct_set_target_warnings(duct_test_dual_quat)
add_test(NAME duct_test_dual_quat COMMAND duct_test_dual_quat)
set_tests_properties(duct_test_dual_quat PROPERTIES LABELS unit)

add_executable(duct_test_geometry_primitives
    test_geometry_primitives.cpp
)

target_link_libraries(duct_test_geometry_primitives PRIVATE duct_core)
duct_set_target_warnings(duct_test_geometry_primitives)
add_test(NAME duct_test_geometry_primitives COMMAND duct_test_geometry_primitives)
set_tests_properties(duct_test_geometry_primitives PROPERTIES LABELS unit)

add_executable(duct_test_random
    test_random.cpp
)

target_link_libraries(duct_test_random PRIVATE duct_core)
duct_set_target_warnings(duct_test_random)
add_test(NAME duct_test_random COMMAND duct_test_random)
set_tests_properties(duct_test_random PROPERTIES LABELS unit)

add_executable(duct_test_curves
    test_curves.cpp
)

target_link_libraries(duct_test_curves PRIVATE duct_core)
duct_set_target_warnings(duct_test_curves)
add_test(NAME duct_test_curves COMMAND duct_test_curves)
set_tests_properties(duct_test_curves PROPERTIES LABELS unit)

add_executable(duct_test_noise
    test_noise.cpp
)

target_link_libraries(duct_test_noise PRIVATE duct_core)
duct_set_target_warnings(duct_test_noise)
add_test(NAME duct_test_noise COMMAND duct_test_noise)
set_tests_properties(duct_test_noise PROPERTIES LABELS unit)

add_executable(duct_test_simd
    test_simd.cpp
)

target_link_libraries(duct_test_simd PRIVATE duct_core)
duct_set_target_warnings(duct_test_simd)
add_test(NAME duct_test_simd COMMAND duct_test_simd)
set_tests_properties(duct_test_simd PROPERTIES LABELS unit)

add_executable(duct_test_swizzle
    test_swizzle.cpp
)

target_link_libraries(duct_test_swizzle PRIVATE duct_core)
duct_set_target_warnings(duct_test_swizzle)
add_test(NAME duct_test_swizzle COMMAND duct_test_swizzle)
set_tests_properties(duct_test_swizzle PROPERTIES LABELS unit)
