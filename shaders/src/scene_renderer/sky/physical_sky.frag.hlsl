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
    float2 footprint = fwidth(float2(length(ray-sun), ray.y));
    return float4(EvaluatePhysicalSkyDirection(skyView, skyViewSampler, ray, sun, height,
                  irradiation, parameters.directionDiameter.w, parameters.transmission.rgb, footprint), 1);
}
