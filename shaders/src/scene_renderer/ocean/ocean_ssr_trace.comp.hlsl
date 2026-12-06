#include "ocean_ssr_compute.hlsli"
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> waterGeom : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState waterGeomSampler : register(s4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> hizPyramid : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState hizPyramidSampler : register(s5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s6, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> hit : register(u7, space0);

float3 WaveBoundary(float2 q, float distance) {
    float3 p = float3(q.x, ocean.optics.x, q.y);
    [unroll] for (uint c = 0; c < 4; ++c) {
        float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        float lod = clamp(log2(max(1e-6, 2 * distance * ocean.projection.y * ocean.lighting.w /
                                   (kLengths[c] * ocean.projection.x))), 0, 8);
        p += ocean.optics.y * fade *
             displacement.SampleLevel(displacementSampler, float3(q / kLengths[c], c), lod).xyz;
    }
    return p;
}
float AboveWaterWeight(float3 x, float distance) {
    float dy = x.y - ocean.optics.x, band = ocean.ssr.z + 0.05;
    if (dy < -band) return 0;
    if (dy > band) return 1;
    float2 q = x.xz;
    [unroll] for (uint j = 0; j < 3; ++j) q += x.xz - WaveBoundary(q, distance).xz;
    float3 wave = WaveBoundary(q, distance);
    float tolerance = max(0.18, 0.06 * band);
    float convergence = 1 - smoothstep(0.5 * tolerance, tolerance, length(wave.xz - x.xz));
    return convergence * smoothstep(-0.08, 0.14, x.y - wave.y);
}
#include "ocean_trace_opaque.hlsli"
float4 Trace(uint2 id) {
    const float z = waterDepth.Load(int3(id, 0));
    if (z >= 1 - 1e-6 || SsrViewDepth(z) > ocean.ssr.w) return 0;
    float2 size = ocean.ssrExtent.xy, uv = (id + 0.5) / ocean.ssrExtent.zw;
    float3 P = SsrWorld(uv, z), V = SsrEye(uv);
    float3 R = reflect(-V, SsrOctDecode(waterGeom.Load(int3(id, 0)).xy));
    float facing = 1 - smoothstep(0.55, 0.85, dot(R, V));
    facing *= smoothstep(-0.03, 0.08, R.y);
    if (facing <= 0) return 0;
    float footprint = length(SsrWorld(uv + float2(1 / size.x, 0), z) - P);
    float3 start = P + max(0.015, footprint) * (R + float3(0, 0.5, 0));
    return TraceAboveWaterOpaque(P,R,start,footprint,facing);
}
[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {
    if (all(id.xy < uint2(ocean.ssrExtent.zw))) hit[id.xy] = Trace(id.xy);
}
