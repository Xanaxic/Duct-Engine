#include "tonemap_dither.hlsli"

Texture2D sceneColor : register(t0, space0);
SamplerState sceneColorSampler : register(s0, space0);

StructuredBuffer<uint> exposureData : register(t1, space0);

cbuffer TonemapParams : register(b0, space1) {
    uint applyDisplayTransform;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float3 AcesFitted(float3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((color * (a * color + b)) / (color * (c * color + d) + e));
}

float4 main(PixelInput input) : SV_Target0 {
    const float3 inputColor = sceneColor.Sample(sceneColorSampler, input.uv).rgb;
    const float3 ldr = applyDisplayTransform != 0
        ? TonemapDither(AcesFitted(max(inputColor * asfloat(exposureData[1025]), 0.0.xxx)),
                        input.position.xy)
        : inputColor;
    return float4(ldr, 1.0);
}
