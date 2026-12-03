#include "../../../../engine/rendering/pipelines/forward/analytic_height_fog.inl"
#ifdef DUCT_FROXEL_MEDIUM
#include "froxel_depth.inc"
#endif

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
#ifndef MEDIUM_CALLER_CLAMPS_DISTANCE
    distance = clamp(distance, 0.0, ray.farDistance);
#endif
    if (MEDIUM_FIELD(mediumFlags).y != 0u && !isSky) {
        const MEDIUM_F4 map = MEDIUM_FIELD(apDistanceMap);
        const float z = clamp(31.0 * log(1.0 + min(distance, map.y) / map.x) * map.z, 0.0, 31.0);
        const uint lo = uint(floor(z));
        const uint hi = min(lo + 1u, 31u);
        const float t = z - float(lo);
        const MEDIUM_F2 q = pixel - MEDIUM_FIELD(jitterUvAndProjection).xy;
        const MEDIUM_F2 a = AerialTileUv(lo, q), b = AerialTileUv(hi, q);
#ifdef DUCT_FROXEL_MEDIUM
        const MEDIUM_F2 aPacked = a * MEDIUM_F2(1.0, 0.5);
        const MEDIUM_F2 bPacked = b * MEDIUM_F2(1.0, 0.5);
        const MEDIUM_F2 lower = MEDIUM_F2(0.0, 0.5);
        const MEDIUM_F3 air = MEDIUM_LERP(MEDIUM_SAMPLE_L(aPacked), MEDIUM_SAMPLE_L(bPacked), t);
        const MEDIUM_F3 tau = MEDIUM_LERP(MEDIUM_SAMPLE_L(aPacked + lower),
                                          MEDIUM_SAMPLE_L(bPacked + lower), t);
#else
        const MEDIUM_F3 air = MEDIUM_LERP(MEDIUM_SAMPLE_L(a), MEDIUM_SAMPLE_L(b), t);
        const MEDIUM_F3 tau = MEDIUM_LERP(MEDIUM_SAMPLE_TAU(a), MEDIUM_SAMPLE_TAU(b), t);
#endif
        color = air + exp(-tau) * color;
    }
    if (MEDIUM_FIELD(mediumFlags).x != 0u) {
        const MEDIUM_F4 fog = MEDIUM_FIELD(fogDensityHeightFalloffStart);
        const MEDIUM_F4 tint = MEDIUM_FIELD(fogColorMaxOpacity);
#ifdef DUCT_FROXEL_MEDIUM
        const MEDIUM_F4 mapping = MEDIUM_FIELD(jitterUvAndProjection);
        const float k = distance >= mapping.w ? DUCT_FROXEL_DEPTH :
            FroxelCoordinate(distance, mapping.z, FroxelDepthLog(mapping.z, mapping.w));
        const MEDIUM_F2 texel = floor(pixel / MEDIUM_FIELD(viewportOriginInvExtent).zw);
        const float gradient = dot(texel, MEDIUM_F2(0.06711056, 0.00583715));
        const float noise = 52.9829189 * (gradient - floor(gradient));
        // Only sample toward the eye. Pin both endpoints to the eye and analytic far fog.
        const float sampleK = k - 0.5 * (noise - floor(noise)) *
            clamp(k, 0.0, 1.0) * clamp(DUCT_FROXEL_DEPTH - k, 0.0, 1.0);
        const MEDIUM_F2 q = pixel - mapping.xy;
        MEDIUM_F4 nearFog = MEDIUM_SAMPLE_FOG(
            MEDIUM_F3(q, (max(sampleK, 1.0) - 0.5) / DUCT_FROXEL_DEPTH));
        nearFog = MEDIUM_LERP(MEDIUM_F4(0.0, 0.0, 0.0, 1.0), nearFog, min(sampleK, 1.0));
        MEDIUM_F3 radiance = nearFog.rgb;
        float transmittance = nearFog.a;
        if (distance > mapping.w) {
            float tau = HeightFogOpticalDepth(fog.x * MEDIUM_FIELD(apDistanceMap).w, fog.y,
                              fog.z, max(fog.w, mapping.w), ray.origin.y, ray.direction.y, distance);
            float farOpacity = HeightFogOpacity(tau, 1.0);
            float forward = max(dot(ray.direction, MEDIUM_FIELD(lightDirectionIntensity).xyz), 0.0);
            MEDIUM_F3 scatter = tint.xyz + MEDIUM_FIELD(fogSunRgbStrength).xyz * pow(forward, 8.0);
            radiance += transmittance * farOpacity * scatter;
            transmittance *= 1.0 - farOpacity;
        }
        float opacity = max(1.0 - transmittance, 0.0);
        float capped = min(opacity, tint.w);
        // Half can quantize T to 1 while the integrated source is still representable.
        float scale = opacity > 0.0 ? capped / opacity : (tint.w > 0.0 ? 1.0 : 0.0);
        color = scale * radiance + (1.0 - capped) * color;
#else
        const float tau = HeightFogOpticalDepth(fog.x, fog.y, fog.z, fog.w, ray.origin.y,
                                                 ray.direction.y, distance);
        const float opacity = HeightFogOpacity(tau, tint.w);
        const float forward = max(dot(ray.direction, MEDIUM_FIELD(lightDirectionIntensity).xyz), 0.0);
        const MEDIUM_F3 scatter = tint.xyz + MEDIUM_FIELD(fogSunRgbStrength).xyz * pow(forward, 8.0);
        color = opacity * scatter + (1.0 - opacity) * color;
#endif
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
