set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_memory_allocator
    SOURCES bench_allocator.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_memory_allocator"
)

duct_add_gtest(duct_bench_core_memory_scratch_allocator
    SOURCES bench_scratch_allocator.cpp
    LIBS duct_core duct_jobs
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_memory_scratch_allocator"
)

duct_add_gtest(duct_bench_core_memory_allocator_adapter
    SOURCES bench_allocator_adapter.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_memory_allocator_adapter"
)

unset(_BENCH_OUT_DIR)
