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

struct WireframePushConstantsData {
    float4x4 model;
    float4 color;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<WireframePushConstantsData> WireframePushConstants;
#else
ConstantBuffer<WireframePushConstantsData> WireframePushConstants : register(b0, space1);
#endif

struct VertexInput {
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float3 position : POSITION0;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    float3 normal : NORMAL0;
#ifdef __spirv__
[[vk::location(2)]]
#endif
    float2 texCoord0 : TEXCOORD0;
#ifdef __spirv__
[[vk::location(3)]]
#endif
    float4 tangent : TANGENT0;
#ifdef __spirv__
[[vk::location(4)]]
#endif
    float2 texCoord1 : TEXCOORD1;
#ifdef __spirv__
[[vk::location(5)]]
#endif
    float4 color : COLOR0;
};

float4 main(VertexInput input) : SV_Position {
    return DuctLogicalClipToNativeClip(
        mul(viewProjection, mul(WireframePushConstants.model, float4(input.position, 1.0))));
}
