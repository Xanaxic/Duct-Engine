#ifdef __spirv__
[[vk::binding(15, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> ssrResolved : register(t15, space1);
#ifdef __spirv__
[[vk::binding(15, 1), vk::combinedImageSampler]]
#endif
SamplerState ssrResolvedSampler : register(s15, space1);

float4 SampleWaterReflection(uint2 pixel) {
    if (ocean.ssr.x <= 0) return 0;
    return ssrResolved.Load(int3(pixel, 0));
}
float3 EvaluateReflectionFallback(float3 scatter, float3 horizon, float3 R, float mip,
                                  float skyVisibility, float macroSky) {
    float3 reflected = scatter * 0.55 + horizon * 0.25;
    [branch] if (skyVisibility > 0)
        reflected = lerp(reflected, EnvironmentRadiance(R, mip), skyVisibility);
    return reflected * macroSky * ocean.lighting.x;
}
