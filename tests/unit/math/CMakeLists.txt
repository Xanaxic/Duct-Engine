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

add_executable(duct_test_math_elementary
    test_math_elementary.cpp
)

target_link_libraries(duct_test_math_elementary PRIVATE duct_core)
duct_set_target_warnings(duct_test_math_elementary)
add_test(NAME duct_test_math_elementary COMMAND duct_test_math_elementary)
set_tests_properties(duct_test_math_elementary PROPERTIES LABELS unit)

add_executable(duct_test_sampling
    test_sampling.cpp
)

target_link_libraries(duct_test_sampling PRIVATE duct_core)
duct_set_target_warnings(duct_test_sampling)
add_test(NAME duct_test_sampling COMMAND duct_test_sampling)
set_tests_properties(duct_test_sampling PROPERTIES LABELS unit)

add_executable(duct_test_fast_math
    test_fast_math.cpp
)

target_link_libraries(duct_test_fast_math PRIVATE duct_core)
duct_set_target_warnings(duct_test_fast_math)
add_test(NAME duct_test_fast_math COMMAND duct_test_fast_math)
set_tests_properties(duct_test_fast_math PROPERTIES LABELS unit)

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

add_executable(duct_test_epsilon
    test_epsilon.cpp
)

target_link_libraries(duct_test_epsilon PRIVATE duct_core)
duct_set_target_warnings(duct_test_epsilon)
add_test(NAME duct_test_epsilon COMMAND duct_test_epsilon)
set_tests_properties(duct_test_epsilon PROPERTIES LABELS unit)

add_executable(duct_test_math_layout
    test_math_layout.cpp
)

target_link_libraries(duct_test_math_layout PRIVATE duct_core)
duct_set_target_warnings(duct_test_math_layout)
add_test(NAME duct_test_math_layout COMMAND duct_test_math_layout)
set_tests_properties(duct_test_math_layout PROPERTIES LABELS unit)

add_executable(duct_test_transform
    test_transform.cpp
)

target_link_libraries(duct_test_transform PRIVATE duct_core)
duct_set_target_warnings(duct_test_transform)
add_test(NAME duct_test_transform COMMAND duct_test_transform)
set_tests_properties(duct_test_transform PROPERTIES LABELS unit)

add_executable(duct_test_projection
    test_projection.cpp
)

target_link_libraries(duct_test_projection PRIVATE duct_core)
duct_set_target_warnings(duct_test_projection)
add_test(NAME duct_test_projection COMMAND duct_test_projection)
set_tests_properties(duct_test_projection PROPERTIES LABELS unit)

add_executable(duct_test_picking
    test_picking.cpp
)

target_link_libraries(duct_test_picking PRIVATE duct_core)
duct_set_target_warnings(duct_test_picking)
add_test(NAME duct_test_picking COMMAND duct_test_picking)
set_tests_properties(duct_test_picking PROPERTIES LABELS unit)

add_executable(duct_test_angle
    test_angle.cpp
)

target_link_libraries(duct_test_angle PRIVATE duct_core)
duct_set_target_warnings(duct_test_angle)
add_test(NAME duct_test_angle COMMAND duct_test_angle)
set_tests_properties(duct_test_angle PROPERTIES LABELS unit)

add_executable(duct_test_culling
    test_culling.cpp
)

target_link_libraries(duct_test_culling PRIVATE duct_core)
duct_set_target_warnings(duct_test_culling)
add_test(NAME duct_test_culling COMMAND duct_test_culling)
set_tests_properties(duct_test_culling PROPERTIES LABELS unit)

add_executable(duct_test_frustum
    test_frustum.cpp
)

target_link_libraries(duct_test_frustum PRIVATE duct_core)
duct_set_target_warnings(duct_test_frustum)
add_test(NAME duct_test_frustum COMMAND duct_test_frustum)
set_tests_properties(duct_test_frustum PROPERTIES LABELS unit)

add_executable(duct_test_bvh
    test_bvh.cpp
)

target_link_libraries(duct_test_bvh PRIVATE duct_core)
duct_set_target_warnings(duct_test_bvh)
add_test(NAME duct_test_bvh COMMAND duct_test_bvh)
set_tests_properties(duct_test_bvh PROPERTIES LABELS unit)

add_executable(duct_test_rect
    test_rect.cpp
)

target_link_libraries(duct_test_rect PRIVATE duct_core)
duct_set_target_warnings(duct_test_rect)
add_test(NAME duct_test_rect COMMAND duct_test_rect)
set_tests_properties(duct_test_rect PROPERTIES LABELS unit)

add_executable(duct_test_packing
    test_packing.cpp
)

target_link_libraries(duct_test_packing PRIVATE duct_core)
duct_set_target_warnings(duct_test_packing)
add_test(NAME duct_test_packing COMMAND duct_test_packing)
set_tests_properties(duct_test_packing PROPERTIES LABELS unit)

add_executable(duct_test_spatial_code
    test_spatial_code.cpp
)

target_link_libraries(duct_test_spatial_code PRIVATE duct_core)
duct_set_target_warnings(duct_test_spatial_code)
add_test(NAME duct_test_spatial_code COMMAND duct_test_spatial_code)
set_tests_properties(duct_test_spatial_code PROPERTIES LABELS unit)

add_executable(duct_test_large_world
    test_large_world.cpp
)

target_link_libraries(duct_test_large_world PRIVATE duct_core)
duct_set_target_warnings(duct_test_large_world)
add_test(NAME duct_test_large_world COMMAND duct_test_large_world)
set_tests_properties(duct_test_large_world PROPERTIES LABELS unit)

add_executable(duct_test_math_properties
    test_math_properties.cpp
)

target_link_libraries(duct_test_math_properties PRIVATE duct_core)
duct_set_target_warnings(duct_test_math_properties)
add_test(NAME duct_test_math_properties COMMAND duct_test_math_properties)
set_tests_properties(duct_test_math_properties PROPERTIES LABELS unit)
