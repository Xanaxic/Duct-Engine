duct_add_gtest(duct_bench_mat4
    SOURCES bench_mat4.cpp
    LIBS duct_core
    LABELS benchmark
)

duct_add_gtest(duct_bench_vec3
    SOURCES bench_vec3.cpp
    LIBS duct_core
    LABELS benchmark
)

duct_add_gtest(duct_bench_simd
    SOURCES bench_simd.cpp
    LIBS duct_core
    LABELS benchmark
)

duct_add_gtest(duct_bench_culling
    SOURCES bench_culling.cpp
    LIBS duct_core
    LABELS benchmark
)

duct_add_gtest(duct_bench_bvh
    SOURCES bench_bvh.cpp
    LIBS duct_core
    LABELS benchmark
)

duct_add_gtest(duct_bench_noise
    SOURCES bench_noise.cpp
    LIBS duct_core
    LABELS benchmark
)
