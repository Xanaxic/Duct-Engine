set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_memory_allocator
    SOURCES bench_allocator.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_memory_allocator"
)

unset(_BENCH_OUT_DIR)
