add_executable(duct_bench_mat4
    bench_mat4.cpp
)

target_link_libraries(duct_bench_mat4 PRIVATE duct_core)
duct_set_target_warnings(duct_bench_mat4)

add_test(NAME duct_bench_mat4 COMMAND duct_bench_mat4)
set_tests_properties(duct_bench_mat4 PROPERTIES LABELS benchmark)

add_executable(duct_bench_vec3
    bench_vec3.cpp
)

target_link_libraries(duct_bench_vec3 PRIVATE duct_core)
duct_set_target_warnings(duct_bench_vec3)

add_test(NAME duct_bench_vec3 COMMAND duct_bench_vec3)
set_tests_properties(duct_bench_vec3 PROPERTIES LABELS benchmark)

add_executable(duct_bench_simd
    bench_simd.cpp
)

target_link_libraries(duct_bench_simd PRIVATE duct_core)
duct_set_target_warnings(duct_bench_simd)

add_test(NAME duct_bench_simd COMMAND duct_bench_simd)
set_tests_properties(duct_bench_simd PROPERTIES LABELS benchmark)

add_executable(duct_bench_culling
    bench_culling.cpp
)

target_link_libraries(duct_bench_culling PRIVATE duct_core)
duct_set_target_warnings(duct_bench_culling)

add_test(NAME duct_bench_culling COMMAND duct_bench_culling)
set_tests_properties(duct_bench_culling PROPERTIES LABELS benchmark)

add_executable(duct_bench_bvh
    bench_bvh.cpp
)

target_link_libraries(duct_bench_bvh PRIVATE duct_core)
duct_set_target_warnings(duct_bench_bvh)

add_test(NAME duct_bench_bvh COMMAND duct_bench_bvh)
set_tests_properties(duct_bench_bvh PROPERTIES LABELS benchmark)

add_executable(duct_bench_noise
    bench_noise.cpp
)

target_link_libraries(duct_bench_noise PRIVATE duct_core)
duct_set_target_warnings(duct_bench_noise)

add_test(NAME duct_bench_noise COMMAND duct_bench_noise)
set_tests_properties(duct_bench_noise PROPERTIES LABELS benchmark)
