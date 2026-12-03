#ifdef __spirv__
[[vk::binding(2, 2), vk::combinedImageSampler]]
#endif
TextureCube<float4> irradianceCubemap : register(t2, space2);
#ifdef __spirv__
[[vk::binding(2, 2), vk::combinedImageSampler]]
#endif
SamplerState irradianceCubemapSampler : register(s2, space2);
#ifdef __spirv__
[[vk::binding(3, 2), vk::combinedImageSampler]]
#endif
TextureCube<float4> prefilterCubemap : register(t3, space2);
#ifdef __spirv__
[[vk::binding(3, 2), vk::combinedImageSampler]]
#endif
SamplerState prefilterCubemapSampler : register(s3, space2);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> aerialRadiance : register(t7, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
SamplerState aerialSampler : register(s7, space0);

#ifdef DUCT_FROXEL_MEDIUM
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> integratedFog : register(t8, space0);
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
SamplerState mediumSampler : register(s8, space0);
#else
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> aerialOpticalDepth : register(t8, space0);
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
SamplerState mediumSampler : register(s8, space0);
#endif
#ifdef __spirv__
[[vk::binding(6, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> physicalSkyView : register(t6, space1);
#ifdef __spirv__
[[vk::binding(6, 1), vk::combinedImageSampler]]
#endif
SamplerState physicalSkySampler : register(s6, space1);
#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
TextureCube<float4> environmentCubemap : register(t1, space2);
#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
SamplerState environmentCubemapSampler : register(s1, space2);

#include "../sky/physical_sky_view.hlsli"
#define MEDIUM_F2 float2
#define MEDIUM_F3 float3
#define MEDIUM_F4 float4
#define MEDIUM_FIELD(name) name
#define MEDIUM_UNPROJECT(v) mul(inverseViewProjection, v)
#define MEDIUM_LERP lerp
#define MEDIUM_SAMPLE_L(uv) aerialRadiance.SampleLevel(aerialSampler, uv, 0).rgb
#ifdef DUCT_FROXEL_MEDIUM
#define MEDIUM_SAMPLE_FOG(uvw) integratedFog.SampleLevel(mediumSampler, uvw, 0)
#else
#define MEDIUM_SAMPLE_TAU(uv) aerialOpticalDepth.SampleLevel(mediumSampler, uv, 0).rgb
#endif
#define MEDIUM_CALLER_CLAMPS_DISTANCE
#include "../fog/camera_medium.inc"
#undef MEDIUM_CALLER_CLAMPS_DISTANCE

float3 EnvironmentRadiance(float3 direction, float lod) {
    return prefilterCubemap.SampleLevel(prefilterCubemapSampler, direction, lod).rgb;
}

float3 HorizonRadiance(float2 azimuth, float skyBlend) {
    if (ocean.background.w == 0.0)
        return ocean.background.rgb;
    const bool physical = ocean.skyIrradianceHeight.w > 0.0;
    const float horizontal = length(azimuth);
    const float2 directionXZ = horizontal > 1e-6 ? azimuth / horizontal : float2(0.0, 1.0);
    // Use a clear upper-hemisphere sample away from the seam. At the limit,
    // approach the sky's horizontal ray with its own exposure and LUT.
    const float y = lerp(physical ? 0.002 : 0.02, 0.0, skyBlend);
    const float3 direction = float3(directionXZ.x * sqrt(1.0 - y * y), y,
                                    directionXZ.y * sqrt(1.0 - y * y));
    if (physical) {
        const float2 uv = SkyUv(direction, ocean.skySunAndMediumRange.xyz, ocean.skyIrradianceHeight.w);
        return LimitSkyRadiance(physicalSkyView.SampleLevel(physicalSkySampler, uv, 0).rgb
                                * ocean.skyIrradianceHeight.xyz);
    }
    return max(environmentCubemap.SampleLevel(environmentCubemapSampler, direction, 0).rgb, 0.0);
}

float3 OceanHorizonColor(float2 uv, MediumRay ray, float pixelAngle) {
    const float maxDistance = ocean.skySunAndMediumRange.w;
    const float height = ocean.optics.x - ray.origin.y;
    const float distance = min(maxDistance, abs(height) / max(abs(ray.direction.y), 1e-8));
    // Resolve the sky limit before the first fully covered pixel, then
    // restore the actual water path over several samples, at any resolution.
    const float grazing = 1.0 - smoothstep(1.5 * pixelAngle, 7.0 * pixelAngle, abs(ray.direction.y));
    const float skyBlend = max(smoothstep(0.64 * maxDistance, maxDistance, distance), grazing);
    const float3 radiance = HorizonRadiance(ray.direction.xz, skyBlend);
    [branch] if (skyBlend >= 1.0)
        return ApplyCameraMedium(radiance, uv, ray, ray.farDistance, true);
    const float3 water = ApplyCameraMedium(radiance, uv, ray, distance, false);
    [branch] if (skyBlend <= 0.0)
        return water;
    // The sky already integrates the atmosphere. Fade to its fog convention,
    // not a second aerial attenuation over the background at the seam.
    const float3 sky = ApplyCameraMedium(radiance, uv, ray, ray.farDistance, true);
    return lerp(water, sky, skyBlend);
}
