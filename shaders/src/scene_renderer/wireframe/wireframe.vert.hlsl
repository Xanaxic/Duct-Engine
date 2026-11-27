#include "../../common/duct_d3d12_clip_space.hlsli"

cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};

cbuffer WireframePushConstants : register(b0, space1) {
    float4x4 model;
    float4 color;
};

struct VertexInput {
    float3 position : POSITION0;
    float3 normal : NORMAL0;
    float2 texCoord0 : TEXCOORD0;
    float4 tangent : TANGENT0;
    float2 texCoord1 : TEXCOORD1;
    float4 color : COLOR0;
};

float4 main(VertexInput input) : SV_Position {
    return DuctLogicalClipToD3D12NativeClip(
        mul(viewProjection, mul(model, float4(input.position, 1.0))));
}
