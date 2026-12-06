#include "ocean_surface_shared.hlsli"
#include "../../common/duct_d3d12_clip_space.hlsli"

#include "ocean_patch.hlsli"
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


#include "ocean_patch_displacement.hlsli"

// Edge-only morph: exact world-space snapping before sampling displacement.
SurfaceVaryings main(float2 gridPosition : POSITION, uint instance : SV_InstanceID) {
    const OceanPatch patch = patches[instance];
    const float2 rest = OceanPatchRest(patch, gridPosition);
    SurfaceVaryings result;
    result.rest = rest;
    result.lod = patch.lodLevel;
    result.world = OceanPatchWorld(rest);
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
