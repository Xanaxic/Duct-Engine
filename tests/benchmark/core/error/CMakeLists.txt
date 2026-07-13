set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_error_result
    SOURCES bench_result.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\;DUCT_BENCH_TARGET=duct_bench_core_error_result"
)

unset(_BENCH_OUT_DIR)
