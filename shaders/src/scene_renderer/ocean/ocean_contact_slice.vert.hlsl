#include "../../common/duct_d3d12_clip_space.hlsli"

struct ContactSliceConstants {
    float4x4 clip;    // object position to the level's orthographic clip space
    float4 height;    // object position to world height
    float4 sections;  // world heights of the four cross-sections
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<ContactSliceConstants> SlicePush : register(b0, space0);

struct SliceVaryings {
    float4 position : SV_Position;
    float4 above : SECTIONS; // fragment height above each cross-section
};

SliceVaryings main(float3 position : POSITION) {
    const float4 object = float4(position, 1);
    SliceVaryings output;
    output.position = mul(SlicePush.clip, object);
#ifndef __spirv__
    output.position = DuctLogicalClipToD3D12NativeClip(output.position);
#endif
    output.above = dot(SlicePush.height, object) - SlicePush.sections;
    return output;
}
