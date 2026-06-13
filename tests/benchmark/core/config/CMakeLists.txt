set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_config_cvar_snapshot
    SOURCES bench_cvar_snapshot.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_config_cvar_snapshot"
)

unset(_BENCH_OUT_DIR)
