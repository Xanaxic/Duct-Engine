#ifndef DUCT_LIGHTMAP_BAKE_CONSTANTS
#define DUCT_LIGHTMAP_BAKE_CONSTANTS

#define DUCT_LM_TRACE_BATCH 0u
#define DUCT_LM_DENOISE_ATROUS 1u
#define DUCT_LM_ENCODE_DIRECTION 2u
#define DUCT_LM_DILATE_AND_PACK 3u
#define DUCT_LM_GROUP_SIZE 8u
#define DUCT_LM_PUSH_BYTES 48u
#define DUCT_LM_PACK16(lo, hi) ((lo) | ((hi) * 65536u))
#define DUCT_LM_CONTROL(op, step) ((op) | ((step) << 8u))
#define DUCT_LM_HEADER_WORDS 4u

#ifdef __cplusplus
#include <cstdint>
namespace duct::render_runtime {
#define DUCT_LM_WORD std::uint32_t
#else
#define DUCT_LM_WORD uint
#endif

// Dispatch tiles are work-block-local. Each lane packs up to two core texels.
struct LightmapBakeParameters {
    DUCT_LM_WORD control;        // operation:8, stepSize:8
    DUCT_LM_WORD tileOrigin;     // x:16, y:16
    DUCT_LM_WORD tileExtent;     // width:16, height:16
    DUCT_LM_WORD pairStart;
    DUCT_LM_WORD pairCount;
    DUCT_LM_WORD items;          // offsets below are uint4 indices, except rowPitchUints
    DUCT_LM_WORD accum;
    DUCT_LM_WORD ping;
    DUCT_LM_WORD pong;
    DUCT_LM_WORD rowPitchUints;  // uint32 units, multiple of four, >= 2*coreWidth
    DUCT_LM_WORD upper;
    DUCT_LM_WORD lower;
};

// Four uint4 header records: identity/pairs, receiver extent/work origin,
// work extent/core offset, core extent. The remaining offsets are in uint4s.
#ifdef __cplusplus
static_assert(sizeof(LightmapBakeParameters) == DUCT_LM_PUSH_BYTES);
} // namespace duct::render_runtime
#endif
#undef DUCT_LM_WORD
#endif
