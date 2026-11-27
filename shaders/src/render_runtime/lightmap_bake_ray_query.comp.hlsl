#include "lightmap_bake_bindings.hlsli"
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
RaytracingAccelerationStructure bakeTlas : register(t2, space0);
#define DUCT_LIGHTMAP_BAKE_RECEIVER
#include "ray_bake_common.hlsli"
#include "ray_bake_mask.hlsli"
#include "ray_bake_trace_hw.hlsli"
#include "lightmap_bake_kernel.hlsli"
