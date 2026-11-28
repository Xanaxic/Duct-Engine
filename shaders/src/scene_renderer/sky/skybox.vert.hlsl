#include "../../common/duct_d3d12_clip_space.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};

struct VertexOutput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float3 direction : TEXCOORD0;
};

float2 FullscreenPosition(uint vertexIndex) {
    if (vertexIndex == 0) {
        return float2(-1.0, -1.0);
    }
    if (vertexIndex == 1) {
        return float2(3.0, -1.0);
    }
    return float2(-1.0, 3.0);
}

VertexOutput main(uint vertexIndex : SV_VertexID) {
    const float2 ndc = FullscreenPosition(vertexIndex);
    float4 worldFar = mul(inverseViewProjection, float4(ndc, 1.0, 1.0));
    worldFar.xyz /= max(worldFar.w, 0.000001);

    VertexOutput output;
    output.direction = worldFar.xyz - cameraPosition.xyz;
    output.position = DuctLogicalClipToNativeClip(float4(ndc, 0.0, 1.0));
    return output;
}
