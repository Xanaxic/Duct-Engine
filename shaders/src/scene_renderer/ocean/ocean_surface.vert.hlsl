#include "ocean_surface_shared.hlsli"
#include "../../common/duct_d3d12_clip_space.hlsli"

struct OceanPatch {
    // Scalar coordinates keep the structured stride at 20 bytes in DXIL and SPIR-V.
    float originX, originZ;
    float patchSize;
    uint lodLevel;
    uint coarseEdges;
};
#ifdef __spirv__
[[vk::binding(0, 1)]]
#endif
StructuredBuffer<OceanPatch> patches : register(t0, space1);
#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t1, space1);
#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s1, space1);


// Edge-only morph: exact world-space snapping before sampling displacement.
SurfaceVaryings main(float2 gridPosition : POSITION, uint instance : SV_InstanceID) {
    const OceanPatch patch = patches[instance];
    const float spacing = patch.patchSize / 16.0;
    float2 rest = float2(patch.originX, patch.originZ) + gridPosition * spacing;
    const float2 uv = gridPosition / 16.0;
    const float morph = max(max((patch.coarseEdges & 1u) ? smoothstep(0.5, 1.0, 1.0 - uv.x) : 0.0,
                                (patch.coarseEdges & 2u) ? smoothstep(0.5, 1.0, uv.x) : 0.0),
                            max((patch.coarseEdges & 4u) ? smoothstep(0.5, 1.0, 1.0 - uv.y) : 0.0,
                                (patch.coarseEdges & 8u) ? smoothstep(0.5, 1.0, uv.y) : 0.0));
    const float coarseSpacing = 2.0 * spacing;
    rest = lerp(rest, floor(rest / coarseSpacing + 0.5) * coarseSpacing, morph);
    const float distance = OceanDistance(rest);
    float3 wave = 0.0;
    [unroll] for (uint c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        const float length = kLengths[c];
        const float texelPx = length / ocean.lighting.w * max(ocean.projection.x, 1.0)
                           / (2.0 * max(distance, 1e-4) * max(ocean.projection.y, 1e-4));
        const float lod = clamp(log2(1.0 / max(texelPx, 1e-6)), 0.0, 8.0);
        wave += fade * displacement.SampleLevel(displacementSampler, float3(rest / length, c), lod).xyz;
    }
    SurfaceVaryings result;
    result.rest = rest;
    result.lod = patch.lodLevel;
    result.world = float3(rest.x, ocean.optics.x, rest.y) + ocean.optics.y * wave;
    result.position = mul(viewProjection, float4(result.world, 1.0));
    // Keep ordinary scene depth up to the camera far plane. Distant water
    // compresses into the range immediately in front of the horizon draw.
    if (ocean.lighting.z > 0.0 && result.position.w > 0.0)
        result.position.z = min(result.position.z, result.position.w * kOceanMeshDepth);
#ifndef __spirv__
    result.position = DuctLogicalClipToD3D12NativeClip(result.position);
#endif
    return result;
}
