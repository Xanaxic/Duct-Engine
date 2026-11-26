#ifndef DUCT_IRRADIANCE_BAKE_PARAMETERS
#define DUCT_IRRADIANCE_BAKE_PARAMETERS

#define DUCT_PROBE_RELOCATE_TRACE 0u
#define DUCT_PROBE_RELOCATE_REDUCE 1u
#define DUCT_PROBE_GEOMETRY_TRACE 2u
#define DUCT_PROBE_GEOMETRY_REDUCE 3u
#define DUCT_PROBE_ENERGY_TRACE 4u
#define DUCT_PROBE_ENERGY_REDUCE 5u
#define DUCT_PROBE_PACK 6u
#define DUCT_PROBE_REVALIDATE 7u
#define DUCT_PROBE_ENERGY_STATUS 8u
#define DUCT_PROBE_DIRECTION_COUNT 36u
#define DUCT_PROBE_MOMENT_COUNT 196u
#define DUCT_PROBE_PACK_WORDS 129u
#define DUCT_PROBE_THREADS 64u
#define DUCT_PROBE_PUSH_BYTES 64u
#ifdef __cplusplus
#include <cstdint>
namespace duct::render_runtime {
#define DUCT_PROBE_UINT std::uint32_t
#else
#define DUCT_PROBE_UINT uint
#endif
struct IrradianceBakeParameters {
    DUCT_PROBE_UINT op, tier, activeSlots, sampleFirst;
    DUCT_PROBE_UINT sampleCount, flags, gridBase, slotBase;
    DUCT_PROBE_UINT hitBase, statsBase, geometryBase, energyBase;
    DUCT_PROBE_UINT pathBase, packedBase, faultBase, sampleStride;
};
#ifdef __cplusplus
static_assert(sizeof(IrradianceBakeParameters) == DUCT_PROBE_PUSH_BYTES);
} // namespace duct::render_runtime
#endif
#undef DUCT_PROBE_UINT
#endif
