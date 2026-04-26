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
