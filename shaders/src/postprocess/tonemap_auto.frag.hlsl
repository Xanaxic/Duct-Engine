#include "tonemap_dither.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D sceneColor : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneColorSampler : register(s0, space0);

#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
StructuredBuffer<uint> exposureData : register(t1, space0);

struct TonemapParamsData {
    uint applyDisplayTransform;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TonemapParamsData> TonemapParams;
#else
ConstantBuffer<TonemapParamsData> TonemapParams : register(b0, space1);
#endif

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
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
    const float3 ldr = TonemapParams.applyDisplayTransform != 0
        ? TonemapDither(AcesFitted(max(inputColor * asfloat(exposureData[1025]), 0.0.xxx)),
                        input.position.xy)
        : inputColor;
    return float4(ldr, 1.0);
}
