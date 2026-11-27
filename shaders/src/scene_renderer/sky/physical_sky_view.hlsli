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
