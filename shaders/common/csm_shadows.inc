#include "shadow_rotation.inc"

float CsmStoredDepth(int cascade, float2 center) {
    return DUCT_CSM_DEPTH(cascade, center * DUCT_CSM_PARAMS.y);
}

float2 CsmClampCenter(float2 center) {
    return clamp(center, float2(0.5, 0.5), DUCT_CSM_PARAMS.zz - 0.5);
}

float CsmBilinearCompare(int cascade, float2 pixel, float reference) {
    float2 base = floor(pixel - 0.5) + 0.5;
    float2 weight = pixel - base;
    float a = reference <= CsmStoredDepth(cascade, CsmClampCenter(base)) ? 1.0 : 0.0;
    float b = reference <= CsmStoredDepth(cascade, CsmClampCenter(base + float2(1, 0))) ? 1.0 : 0.0;
    float c = reference <= CsmStoredDepth(cascade, CsmClampCenter(base + float2(0, 1))) ? 1.0 : 0.0;
    float d = reference <= CsmStoredDepth(cascade, CsmClampCenter(base + float2(1, 1))) ? 1.0 : 0.0;
    return DUCT_CSM_LERP(DUCT_CSM_LERP(a, b, weight.x), DUCT_CSM_LERP(c, d, weight.x), weight.y);
}

float CsmRotation(float2 pixel, float3 world, float texelWorld) {
    if (DUCT_CSM_FLAGS.z == 0u)
        return ViewportShadowRotation(pixel, DUCT_CSM_FLAGS.w);
    uint3 q = DUCT_SHADOW_UINT(int3(floor(world / max(texelWorld, 0.001))));
    uint bits = ShadowNoiseBits(q.x * 747796405u ^ q.y * 2891336453u ^ q.z * 277803737u);
    return 6.28318530718 * (float(bits >> 8u) / 16777216.0);
}

float2 CsmTapCenter(float2 pixel, float radius, float theta) {
    return CsmClampCenter(floor(pixel + radius * float2(cos(theta), sin(theta))) + 0.5);
}

float SampleCsmCascade(int cascade, float3 world, float3 normal, float cosine, float rotation) {
    const float tw = DUCT_CSM_TEXEL_WORLD[cascade];
    const float dr = DUCT_CSM_DEPTH_RANGE[cascade];
    world += normal * (DUCT_CSM_OFFSETS.y * tw * (1.0 - cosine));
    float4 clip = DUCT_CSM_PROJECT(cascade, float4(world, 1.0));
    float3 coord = clip.xyz / clip.w;
    coord.xy = coord.xy * 0.5 + 0.5;
    if (DUCT_CSM_OUTSIDE(coord)) return 1.0;
    const float bias = DUCT_CSM_OFFSETS.x * tw / dr;
    const float2 pixel = coord.xy * DUCT_CSM_PARAMS.z;
    const float tanHalfAngle = DUCT_CSM_PARAMS.x;
    if (tanHalfAngle <= 0.0)
        return CsmBilinearCompare(cascade, pixel, coord.z - bias);

    // The projected XY rows, including the clip-Y sign, point along increasing map U/V.
    float3 uAxis = normalize(DUCT_CSM_ROW(cascade, 0));
    float3 vAxis = normalize(DUCT_CSM_ROW(cascade, 1));
    float2 slope = float2(dot(normal, uAxis), dot(normal, vAxis)) / max(cosine, 0.1);
    float magnitude = length(slope);
    if (magnitude > 4.0) slope *= 4.0 / magnitude;
    float2 dzPerTexel = slope * (tw / dr);

    const float kCsmMaxBlockerSearchMeters = 20.0;
    const float kCsmMinFilterRadiusTexels = 0.75;
    const float kCsmMaxFilterRadiusTexels = 10.0;
    const uint kCsmTapCount = 16u;
    float searchRadius = clamp(kCsmMaxBlockerSearchMeters * tanHalfAngle / tw,
                               1.0, kCsmMaxFilterRadiusTexels);
    float blockerDistance = 0.0;
    uint blockers = 0u;
    for (uint i = 0u; i < kCsmTapCount; ++i) {
        float r = (float(i) + 0.5) / float(kCsmTapCount);
        float2 tap = CsmTapCenter(pixel, r * searchRadius, float(i) * 2.39996323 + rotation);
        float planeZ = coord.z + dot(dzPerTexel, tap - pixel);
        float stored = CsmStoredDepth(cascade, tap);
        if (stored < 1.0 && stored < planeZ - bias) {
            blockerDistance += max(planeZ - stored, 0.0);
            ++blockers;
        }
    }
    if (blockers == 0u) return 1.0;

    float avgBlockerDistWorld = (blockerDistance / float(blockers)) * dr;
    float penumbra = clamp(avgBlockerDistWorld * tanHalfAngle / tw,
                           kCsmMinFilterRadiusTexels, kCsmMaxFilterRadiusTexels);
    float visible = 0.0;
    for (uint i = 0u; i < kCsmTapCount; ++i) {
        float r = sqrt((float(i) + 0.5) / float(kCsmTapCount));
        float2 tap = CsmTapCenter(pixel, r * penumbra, float(i) * 2.39996323 + rotation + 1.57079633);
        float reference = coord.z + dot(dzPerTexel, tap - pixel) - bias;
        float stored = CsmStoredDepth(cascade, tap);
        visible += stored >= 1.0 || reference <= stored ? 1.0 : 0.0;
    }
    return visible / float(kCsmTapCount);
}

float SampleShadowCSM(float3 worldPosition, float3 geometricNormal, float3 lightDirection,
                      float2 pixel) {
    if (DUCT_CSM_FLAGS.x == 0u) return 1.0;
    float depth = dot(worldPosition - DUCT_CSM_CAMERA.xyz, DUCT_CSM_VIEW.xyz);
    if (depth < DUCT_CSM_VIEW.w || depth > DUCT_CSM_SPLIT.w) return 1.0;
    int cascade = depth <= DUCT_CSM_SPLIT.x ? 0 : depth <= DUCT_CSM_SPLIT.y ? 1 :
                  depth <= DUCT_CSM_SPLIT.z ? 2 : 3;
    float cosine = clamp(dot(geometricNormal, lightDirection), 0.0, 1.0);
    float rotation = DUCT_CSM_PARAMS.x > 0.0
        ? CsmRotation(pixel, worldPosition, DUCT_CSM_TEXEL_WORLD[cascade]) : 0.0;
    float shadow = SampleCsmCascade(cascade, worldPosition, geometricNormal, cosine, rotation);
    if (cascade < 3) {
        float start = cascade == 0 ? DUCT_CSM_VIEW.w : DUCT_CSM_SPLIT[cascade - 1];
        float end = DUCT_CSM_SPLIT[cascade];
        float band = (end - start) * DUCT_CSM_OFFSETS.z;
        float weight = clamp((depth - (end - band)) / band, 0.0, 1.0);
        if (weight > 0.0)
            shadow = DUCT_CSM_LERP(shadow, SampleCsmCascade(cascade + 1, worldPosition,
                                                           geometricNormal, cosine, rotation), weight);
    }
    float fadeWidth = DUCT_CSM_OFFSETS.w * (DUCT_CSM_SPLIT.w > 0.0
        ? DUCT_CSM_SPLIT.w : DUCT_CSM_SPLIT.w - DUCT_CSM_VIEW.w);
    float fadeStart = DUCT_CSM_SPLIT.w - fadeWidth;
    float fade = clamp((depth - fadeStart) / fadeWidth, 0.0, 1.0);
    return DUCT_CSM_LERP(shadow, 1.0, fade);
}
