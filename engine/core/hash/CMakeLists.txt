add_library(duct_sha256_kernel OBJECT sha256.cpp)
duct_optimize_debug_objects(duct_sha256_kernel)
target_compile_definitions(duct_sha256_kernel PRIVATE
    $<TARGET_PROPERTY:duct_core,COMPILE_DEFINITIONS>
)
