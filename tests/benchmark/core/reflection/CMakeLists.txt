set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_reflection_metadata
    SOURCES bench_reflection_metadata.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_reflection_metadata"
)

unset(_BENCH_OUT_DIR)
