#include "ocean_common.hlsli"

#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
#ifdef DUCT_CAPILLARY_FFT
Texture2D<float4> axisInput : register(t0, space0);
#else
Texture2DArray<float4> axisInput : register(t0, space0);
#endif
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState pointSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
#ifdef DUCT_CAPILLARY_FFT
RWTexture2D<float4> axisOutput : register(u1, space0);
#else
RWTexture2DArray<float4> axisOutput : register(u1, space0);
#endif

groupshared float4 values[1024];

int3 Coordinate(uint offset, uint row, uint slice) {
    return simulation.axis == 0 ? int3(offset, row, slice) : int3(row, offset, slice);
}

// One group owns a complete line, including all butterfly stages. The 256-thread
// group size is valid on both backends; Ultra uses two butterflies per thread.
[numthreads(256, 1, 1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    const uint n = simulation.size;
    for (uint i = lane; i < n; i += 256) {
        const uint reversed = reversebits(i) >> (32 - simulation.logSize);
#ifdef DUCT_CAPILLARY_FFT
        values[reversed] = axisInput.Load(int3(Coordinate(i, group.y, 0).xy, 0));
#else
        values[reversed] = axisInput.SampleLevel(pointSampler, float3((float2(Coordinate(i, group.y, group.z).xy) + 0.5) / n, group.z), 0);
#endif
    }
    GroupMemoryBarrierWithGroupSync();

    for (uint halfLength = 1; halfLength < n; halfLength <<= 1) {
        for (uint i = lane; i < n / 2; i += 256) {
            const uint j = i % halfLength;
            const uint first = 2 * (i - j) + j;
            const uint second = first + halfLength;
            float s, c;
            sincos(kPi * float(j) / float(halfLength), s, c);
            const float4 a = values[first], b = values[second];
            const float2 w = float2(c, s);
            const float4 weighted = float4(ComplexProduct(b.xy, w), ComplexProduct(b.zw, w));
            values[first] = a + weighted;
            values[second] = a - weighted;
        }
        GroupMemoryBarrierWithGroupSync();
    }
    for (uint i = lane; i < n; i += 256)
#ifdef DUCT_CAPILLARY_FFT
        axisOutput[Coordinate(i, group.y, 0).xy] = values[i] / float(n);
#else
        axisOutput[Coordinate(i, group.y, group.z)] = values[i] / float(n);
#endif
}
