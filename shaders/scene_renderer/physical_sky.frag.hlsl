#include "physical_sky_view.hlsli"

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
#ifdef __spirv__
[[vk::binding(0, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> skyView : register(t0, space1);
#ifdef __spirv__
[[vk::binding(0, 1), vk::combinedImageSampler]]
#endif
SamplerState skyViewSampler : register(s0, space1);

struct SkyParameters {
    float4 directionDiameter;
    float4 irradianceHeight;
    float4 transmission;
};
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<SkyParameters> parameters;
#else
ConstantBuffer<SkyParameters> parameters : register(b0, space2);
#endif

struct PixelInput {
    float4 position : SV_Position;
    float3 direction : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    const float3 ray = normalize(input.direction);
    const float3 sun = parameters.directionDiameter.xyz;
    const float height = parameters.irradianceHeight.w;
    const float3 irradiation = parameters.irradianceHeight.xyz;
    const float2 uv = SkyUv(ray, sun, height);
    float3 color = skyView.SampleLevel(skyViewSampler, uv, 0).rgb * irradiation;
    const float a = 0.5 * parameters.directionDiameter.w;
    if (a > 0.0) {
        // Chord distance resolves sub-degree disks without the precision loss of acos(dot).
        const float distance = length(ray - sun);
        const float radius = 2.0 * sin(0.5 * a);
        const float horizon = ray.y - AtmosHorizon(height);
        const float aa = max(fwidth(distance), 1.0e-6);
        const float horizonAa = max(fwidth(horizon), 1.0e-6);
        const float horizonCoverage = smoothstep(-0.5 * horizonAa, 0.5 * horizonAa, horizon);
        const float diskCoverage = 1.0 - smoothstep(radius - 0.5 * aa, radius + 0.5 * aa, distance);
        const float r = saturate(distance / radius);
        const float limb = 0.4 + 0.6 * sqrt(saturate(1.0 - r * r));
        const float projectedRadius = sin(a);
        const float inverseArea = rcp(max(0.8 * kAtmospherePi * projectedRadius * projectedRadius, 1.0e-20));
        color += irradiation * parameters.transmission.rgb *
            (limb * inverseArea * diskCoverage * horizonCoverage);
    }
    return float4(LimitSkyRadiance(color), environmentFlags.z != 0 ? 65504.0 : 1.0);
}
