#include "ocean_surface_shared.hlsli"
#ifdef __spirv__
[[vk::binding(2, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float2> slopeData : register(t2, space1);
#ifdef __spirv__
[[vk::binding(2, 1), vk::combinedImageSampler]]
#endif
SamplerState slopeSampler : register(s2, space1);
#ifdef __spirv__
[[vk::binding(7, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> foamDerivatives : register(t7, space1);
#ifdef __spirv__
[[vk::binding(7, 1), vk::combinedImageSampler]]
#endif
SamplerState foamDerivativesSampler : register(s7, space1);
#ifdef __spirv__
[[vk::binding(13, 1), vk::combinedImageSampler]]
#endif
Texture2D<float> opaqueDepth : register(t13, space1);
#ifdef __spirv__
[[vk::binding(13, 1), vk::combinedImageSampler]]
#endif
SamplerState opaqueDepthSampler : register(s13, space1);

#include "ocean_surface_normal.hlsli"
#include "ocean_ssr_geometry.hlsli"
float2 SurfaceSlope(float3 tx, float3 tz) {
    float3 n = GeometricWaterNormal(cross(tz, tx));
    return -ocean.optics.w * n.xz / max(0.15, n.y);
}

#ifdef DUCT_SPLIT_VIEW
#include "ocean_boundary_topology.hlsli"
#ifdef __spirv__
[[vk::binding(16,1),vk::combinedImageSampler]]
#endif
Texture2D<float> nearCoverage : register(t16,space1);
#ifdef __spirv__
[[vk::binding(16,1),vk::combinedImageSampler]]
#endif
SamplerState nearCoverageSampler : register(s16,space1);
#ifdef __spirv__
[[vk::binding(17,1),vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceTag : register(t17,space1);
#ifdef __spirv__
[[vk::binding(17,1),vk::combinedImageSampler]]
#endif
SamplerState interfaceTagSampler : register(s17,space1);
#ifdef __spirv__
[[vk::binding(18,1),vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceDepth : register(t18,space1);
#ifdef __spirv__
[[vk::binding(18,1),vk::combinedImageSampler]]
#endif
SamplerState interfaceDepthSampler : register(s18,space1);
#endif
float4 main(SurfaceVaryings input, bool front:SV_IsFrontFace) : SV_Target0 {
    float2 dx = ddx(input.rest), dy = ddy(input.rest);
    int3 p=int3(uint2(input.position.xy),0);
    float opaque=opaqueDepth.Load(p);
    if (input.position.z > opaque) discard;
#ifdef DUCT_SPLIT_VIEW
    float z=interfaceDepth.Load(p); uint tag=uint(round(interfaceTag.Load(p)*255));
    OceanPath path=ClassifyOceanPath(nearCoverage.Load(p),tag,z,opaque);
    if(!front || tag!=1 || path.topology!=2 || abs(input.position.z-z)>2e-7) discard;
#endif

    const float4 bandGain = float4(1.0, 0.72, 0.28, 0.06);
    float distance = OceanDistance(input.rest);
    float3 tx = float3(1, 0, 0), tz = float3(0, 0, 1);
    float2 delta = 0;
    [unroll] for (uint c = 0; c < 4; ++c) {
        float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        float wavelength = kLengths[c];
        float3 uv = float3(input.rest / wavelength, c);
        // Keep the accepted trace footprint at all four bands. Its slope also supplies
        // the complementary residual, so it never needs a second texture sample.
        float2 gx = (dx * exp2(1.25)) / wavelength, gy = (dy * exp2(1.25)) / wavelength;
        float2 slope = slopeData.SampleGrad(slopeSampler, uv, gx, gy);
        float3 j = foamDerivatives.SampleGrad(foamDerivativesSampler, uv, gx, gy).xyz;
        float weight = fade * ocean.optics.y;
        float traceWeight = weight * bandGain[c];
        float chop = traceWeight * CascadeChoppiness(c, ocean.bubbles.w);
        tx += float3(chop * j.x, traceWeight * slope.x, chop * j.z);
        tz += float3(chop * j.z, traceWeight * slope.y, chop * j.y);
        delta += (1.0 - bandGain[c]) * weight * slope;
    }
    delta *= ocean.optics.w;
    float2 traceSlope = SurfaceSlope(tx, tz);
    traceSlope *= rsqrt(1.0 + dot(traceSlope, traceSlope) / (0.38 * 0.38));
    float3 n = normalize(float3(-traceSlope.x, 1.0, -traceSlope.y));
    n = VisibleWaterNormal(n, SsrEye(input.position.xy / ocean.ssrExtent.zw));
    float alphaBase = lerp(0.008, 0.045, saturate(ocean.optics.z * ocean.optics.z));
    float2 variance = 0.5 * alphaBase * alphaBase + min(0.15 * delta * delta, 0.0008);
    return float4(SsrOctEncode(n), variance);
}
