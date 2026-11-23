#ifndef DUCT_LIGHTMAP_BAKE_CONSTANTS
#define DUCT_LIGHTMAP_BAKE_CONSTANTS

#define DUCT_LM_TRACE_BATCH 0u
#define DUCT_LM_DENOISE_ATROUS 1u
#define DUCT_LM_ENCODE_DIRECTION 2u
#define DUCT_LM_DILATE_AND_PACK 3u
#define DUCT_LM_GROUP_SIZE 8u
#define DUCT_LM_SKY_SIZE 32u
#define DUCT_LM_PUSH_BYTES 48u
#define DUCT_LM_PACK16(lo, hi) ((lo) | ((hi) * 65536u))
#define DUCT_LM_CONTROL(op, size, step) ((op) | ((step) << 8u) | ((size) << 16u))

#ifdef __cplusplus
#include <cstdint>
namespace duct::render_runtime {
#define DUCT_LM_WORD std::uint32_t
#else
#define DUCT_LM_WORD uint
#endif

// A tile is receiver-local, in texels. The pack pass owns complete pairs of adjacent
// texels: tile X and width must be even. Pair batches are contiguous, starting at zero.
struct LightmapBakeParameters {
    DUCT_LM_WORD control;        // operation:8, stepSize:8, receiver side size:16
    DUCT_LM_WORD tileOrigin;     // x:16, y:16
    DUCT_LM_WORD tileExtent;     // width:16, height:16
    DUCT_LM_WORD pairRange;      // pairStart:16, pairCount:16
    DUCT_LM_WORD pairsReceiver;  // totalPairs:16 (1..65535), packed receiver index:16
    DUCT_LM_WORD items;          // offsets below are uint4 indices, except rowPitchUints
    DUCT_LM_WORD accum;
    DUCT_LM_WORD ping;
    DUCT_LM_WORD pong;
    DUCT_LM_WORD rowPitchUints;  // uint32 units, multiple of four, >= 2*size
    DUCT_LM_WORD upper;
    DUCT_LM_WORD lower;
};

// N=size*size. Dense offsets: items=0, accum=4N, ping=6N, pong=8N.
// TRACE (last batch) -> ping; steps 1/2/4 -> pong/ping/pong; ENCODE -> ping.
// Align upper >= 10N and lower >= upper + size*rowPitchUints/4 to the device's
// buffer-copy offset alignment. Required uint4 count = lower + size*rowPitchUints/4.
// Upload items by gathering receiver rows from the CPU half-page; no whole-atlas stride.
#ifdef __cplusplus
static_assert(sizeof(LightmapBakeParameters) == DUCT_LM_PUSH_BYTES);
} // namespace duct::render_runtime
#endif
#undef DUCT_LM_WORD
#endif
