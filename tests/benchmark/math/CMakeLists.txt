# Inject DUCT_BENCH_OUTPUT_DIR and DUCT_BENCH_TARGET per benchmark target.
#
# CMake list-separator note (empirically verified with CMake 4.2.3 / CTest 4.2.3):
# Two env vars must be stored in a single ENVIRONMENT list element separated by a
# literal semicolon (CTest splits on ";" at launch time). Inside CMake double-quoted
# strings, "\\;" produces a literal backslash+semicolon in the variable; when that
# variable is later expanded unquoted, CMake treats "\;" as a list-separator escape
# (= literal semicolon in one element, not a split point). The resulting single string
# "VAR1=val1;VAR2=val2" is what CTest expects for the ENVIRONMENT property.
#
# Alternative tested: passing two separate items (item1 [item2]) causes gtest_discover_tests
# to emit them as two bracket-string entries in _tests.cmake, but CTest 4.2 only
# applies the first one — confirmed broken.  The \\; approach is the correct one.

set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_mat4
    SOURCES bench_mat4.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_mat4"
)

duct_add_gtest(duct_bench_vec3
    SOURCES bench_vec3.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_vec3"
)

duct_add_gtest(duct_bench_simd
    SOURCES bench_simd.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_simd"
)

duct_add_gtest(duct_bench_culling
    SOURCES bench_culling.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_culling"
)

duct_add_gtest(duct_bench_bvh
    SOURCES bench_bvh.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_bvh"
)

duct_add_gtest(duct_bench_noise
    SOURCES bench_noise.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_noise"
)

unset(_BENCH_OUT_DIR)
