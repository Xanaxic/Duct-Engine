#include "../../engine/rendering/pipelines/forward/analytic_height_fog.inl"

MEDIUM_F3 MediumUnproject(MEDIUM_F2 screen, float depth) {
    const MEDIUM_F4 world = MEDIUM_UNPROJECT(MEDIUM_F4(2.0 * screen - 1.0, depth, 1.0));
    return world.xyz / world.w;
}

struct MediumRay {
    MEDIUM_F3 origin;
    MEDIUM_F3 direction;
    float farDistance;
};

MediumRay MediumPixelRay(MEDIUM_F2 screen) {
    MediumRay ray;
    ray.origin = MEDIUM_FIELD(mediumFlags).z != 0u ? MediumUnproject(screen, 0.0)
                                                 : MEDIUM_FIELD(cameraPosition).xyz;
    const MEDIUM_F3 segment = MediumUnproject(screen, 1.0) - ray.origin;
    ray.farDistance = length(segment);
    ray.direction = segment / ray.farDistance;
    return ray;
}

MEDIUM_F2 AerialTileUv(uint layer, MEDIUM_F2 q) {
    return (32.0 * MEDIUM_F2(float(layer % 8u), float(layer / 8u)) +
            MEDIUM_F2(0.5, 0.5) + 31.0 * clamp(q, 0.0, 1.0)) / MEDIUM_F2(256.0, 128.0);
}

MEDIUM_F3 ApplyCameraMedium(MEDIUM_F3 color, MEDIUM_F2 pixel, MediumRay ray, float distance,
                            bool isSky) {
    distance = clamp(distance, 0.0, ray.farDistance);
    if (MEDIUM_FIELD(mediumFlags).y != 0u && !isSky) {
        const MEDIUM_F4 map = MEDIUM_FIELD(apDistanceMap);
        const float z = clamp(31.0 * log(1.0 + min(distance, map.y) / map.x) * map.z, 0.0, 31.0);
        const uint lo = uint(floor(z));
        const uint hi = min(lo + 1u, 31u);
        const float t = z - float(lo);
        const MEDIUM_F2 q = pixel - MEDIUM_FIELD(jitterUvAndProjection).xy;
        const MEDIUM_F2 a = AerialTileUv(lo, q), b = AerialTileUv(hi, q);
        const MEDIUM_F3 air = MEDIUM_LERP(MEDIUM_SAMPLE_L(a), MEDIUM_SAMPLE_L(b), t);
        const MEDIUM_F3 tau = MEDIUM_LERP(MEDIUM_SAMPLE_TAU(a), MEDIUM_SAMPLE_TAU(b), t);
        color = air + exp(-tau) * color;
    }
    if (MEDIUM_FIELD(mediumFlags).x != 0u) {
        const MEDIUM_F4 fog = MEDIUM_FIELD(fogDensityHeightFalloffStart);
        const MEDIUM_F4 tint = MEDIUM_FIELD(fogColorMaxOpacity);
        const float tau = HeightFogOpticalDepth(fog.x, fog.y, fog.z, fog.w, ray.origin.y,
                                                 ray.direction.y, distance);
        const float opacity = HeightFogOpacity(tau, tint.w);
        const float forward = max(dot(ray.direction, MEDIUM_FIELD(lightDirectionIntensity).xyz), 0.0);
        const MEDIUM_F3 scatter = tint.xyz + MEDIUM_FIELD(fogSunRgbStrength).xyz * pow(forward, 8.0);
        color = opacity * scatter + (1.0 - opacity) * color;
    }
    return color;
}

MEDIUM_F3 ApplyTransparentMedium(MEDIUM_F3 color, MEDIUM_F2 pixel, MEDIUM_F3 worldPosition) {
    const MEDIUM_F4 viewport = MEDIUM_FIELD(viewportOriginInvExtent);
    const MEDIUM_F2 screen = (pixel - viewport.xy) * viewport.zw;
    const MediumRay ray = MediumPixelRay(screen);
    const float distance = dot(worldPosition - ray.origin, ray.direction);
    return ApplyCameraMedium(color, screen, ray, distance, false);
}
