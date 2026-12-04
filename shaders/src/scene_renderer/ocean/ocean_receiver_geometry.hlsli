#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"
#include "ocean_receiver_depth.hlsli"

// Quan–Fry relative dispersion anchored to the established green-water IOR.
static const float3 kWaterIor = float3(1.3299, 1.3330, 1.3380);
float3 ReceiverNormal(ReceiverHit h) {
    float3 n;
    if (ocean.interaction.w > 0 &&
        DecodeSceneViewNormal(opaqueNormal.Load(int3(h.uv * ReceiverExtent(), 0)), n))
        return normalize(mul(n, (float3x3)ocean.view));
    float3 a, b;
    if (!ReceiverAxis(h, float2(1, 0) / ReceiverExtent(), a) ||
        !ReceiverAxis(h, float2(0, 1) / ReceiverExtent(), b))
        return 0;
    n = cross(a, b);
    float3 toNear = ReceiverWorld(h.uv, 0) - h.p;
    return dot(n, n) > 1e-16 ? normalize(n) * (dot(n, toNear) < 0 ? -1 : 1) : 0;
}
#include "ocean_wave_point.hlsli"

void WaveTangents(float2 q, float width, out float3 a, out float3 b) {
    a = float3(1, 0, 0);
    b = float3(0, 0, 1);
    [unroll] for (uint c = 0; c < 4; ++c) {
        float3 uv = float3(q / kLengths[c], c);
        float lod = max(0, log2(width * ocean.lighting.w / kLengths[c]));
        float3 j = foamDerivatives.SampleLevel(foamDerivativesSampler, uv, lod).xyz *
                   CascadeChoppiness(c, ocean.bubbles.w);
        float2 g = slopeData.SampleLevel(slopeSampler, uv, lod);
        a += ocean.optics.y * float3(j.x, g.x, j.z);
        b += ocean.optics.y * float3(j.z, g.y, j.y);
    }
}
float3 WaveNormal(float2 q, float width) {
    float3 a, b;
    WaveTangents(q, width, a, b);
    return normalize(cross(b, a));
}
