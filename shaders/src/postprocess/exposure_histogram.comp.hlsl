#include "exposure_buffer.inc"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint> exposureData : register(u0, space0);

struct Parameters { uint width, height, sampleStride, reserved; };
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneColor : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneColorSampler : register(s1, space0);

groupshared uint sH[kBins], sM[kBins], sLo[kBins], sHi[kBins];

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID, uint lid : SV_GroupIndex) {
    sH[lid] = sM[lid] = sHi[lid] = 0u;
    sLo[lid] = 0x7f800000u;
    GroupMemoryBarrierWithGroupSync();

    const uint2 extent = uint2(parameters.width, parameters.height);
    const uint2 start = id.xy * parameters.sampleStride;
    if (all(start < extent)) {
        const uint2 end = min(start + parameters.sampleStride, extent);
        const uint2 pixel = start + (end - start - 1u) / 2u;
        const float2 uv = (float2(pixel) + 0.5) / float2(extent);
        const float3 rgb = sceneColor.SampleLevel(sceneColorSampler, uv, 0).rgb;
        if (IsFiniteBits(rgb.r) && IsFiniteBits(rgb.g) && IsFiniteBits(rgb.b)) {
            const float L = dot(rgb, float3(0.2126, 0.7152, 0.0722));
            if (IsFiniteBits(L) && L > 0.0) {
                const float Lc = clamp(L, exp2(kMinLogLum), exp2(20.0));
                const float z = (log2(Lc) - kMinLogLum) / kBinWidth;
                const uint i = min(uint(floor(max(z, 0.0))), kBins - 1u);
                const uint q = uint(floor(63.0 * saturate(z - float(i)) + 0.5));
                const float2 p = 2.0 * uv - 1.0;
                const float t = saturate(1.0 - dot(p, p));
                const uint w = 4u + uint(floor(4.0 * t * t * (3.0 - 2.0 * t) + 0.5));
                InterlockedAdd(sH[i], w);
                InterlockedAdd(sM[i], w * q);
                InterlockedMin(sLo[i], asuint(Lc));
                InterlockedMax(sHi[i], asuint(Lc));
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();
    // At most 8,294,400 samples at w <= 8 and q <= 63: H <= 66,355,200;
    // M <= 4,180,377,600. Both fit in uint, including when all samples hit one bin.
    if (sH[lid] != 0u) {
        InterlockedAdd(exposureData[lid], sH[lid]);
        InterlockedAdd(exposureData[kMoment + lid], sM[lid]);
        InterlockedMin(exposureData[kLow + lid], sLo[lid]);
        InterlockedMax(exposureData[kHigh + lid], sHi[lid]);
    }
}
