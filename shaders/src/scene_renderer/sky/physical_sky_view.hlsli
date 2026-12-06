#include "../../../../engine/rendering/scene_renderer/physical_atmosphere_shared.h"

static const uint2 kSkySize = uint2(192, 108);
static const uint kSkyHemisphereRows = 54;

float3 SkyRay(uint2 pixel, float height) {
    const bool below = pixel.y >= kSkyHemisphereRows;
    const float horizon = acos(AtmosHorizon(height));
    const float t = (pixel.y % kSkyHemisphereRows) / float(kSkyHemisphereRows - 1);
    const float theta = below ? horizon + (kAtmospherePi - horizon) * t * t
                             : horizon * (1.0 - (1.0 - t) * (1.0 - t));
    const float phi = (pixel.x / float(kSkySize.x - 1)) * kAtmospherePi;
    return float3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi));
}

float2 SkyUv(float3 direction, float3 sun, float height) {
    const float theta = acos(clamp(direction.y, -1.0, 1.0));
    const float horizon = acos(AtmosHorizon(height));
    const float2 flat = direction.xz;
    const float2 sunFlat = sun.xz;
    const float product = dot(flat, flat) * dot(sunFlat, sunFlat);
    const float azimuth = product > 1.0e-10
        ? acos(clamp(dot(flat, sunFlat) * rsqrt(product), -1.0, 1.0)) / kAtmospherePi : 0.0;
    const bool below = theta > horizon;
    const float t = below ? sqrt(saturate((theta - horizon) / (kAtmospherePi - horizon)))
                          : 1.0 - sqrt(saturate(1.0 - theta / horizon));
    const float row = t * (kSkyHemisphereRows - 1) + (below ? kSkyHemisphereRows : 0);
    return (float2(azimuth * (kSkySize.x - 1), row) + 0.5) / kSkySize;
}

float3 LimitSkyRadiance(float3 color) {
    return color * (65000.0 / max(65000.0, max(color.r, max(color.g, color.b))));
}

float3 EvaluatePhysicalSkyDirection(Texture2D<float4> skyView, SamplerState skyViewSampler,
    float3 ray, float3 sun, float height, float3 irradiation, float diameter,
    float3 transmission, float2 angularWidth) {
    const float2 uv = SkyUv(ray, sun, height);
    float3 color = skyView.SampleLevel(skyViewSampler, uv, 0).rgb * irradiation;
    const float a = 0.5 * diameter;
    if (a > 0.0) {
        // Chord distance resolves sub-degree disks without the precision loss of acos(dot).
        const float distance = length(ray - sun);
        const float radius = 2.0 * sin(0.5 * a);
        const float horizon = ray.y - AtmosHorizon(height);
        const float aa = max(angularWidth.x, 1.0e-6);
        const float horizonAa = max(angularWidth.y, 1.0e-6);
        const float horizonCoverage = smoothstep(-0.5 * horizonAa, 0.5 * horizonAa, horizon);
        const float diskCoverage = 1.0 - smoothstep(radius - 0.5 * aa, radius + 0.5 * aa, distance);
        const float r = saturate(distance / radius);
        const float limb = 0.4 + 0.6 * sqrt(saturate(1.0 - r * r));
        const float projectedRadius = sin(a);
        const float inverseArea = rcp(max(0.8 * kAtmospherePi * projectedRadius * projectedRadius, 1.0e-20));
        color += irradiation * transmission *
            (limb * inverseArea * diskCoverage * horizonCoverage);
    }
    return LimitSkyRadiance(color);
}
