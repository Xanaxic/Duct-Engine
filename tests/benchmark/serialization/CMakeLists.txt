set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_serialization_reflection_marshal
    SOURCES bench_serialization_reflection_marshal.cpp
    LIBS duct_serialization
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_serialization_reflection_marshal"
)

unset(_BENCH_OUT_DIR)
