#include "gtao_parameters.hlsli"

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<GtaoParameters> parameters;
#else
ConstantBuffer<GtaoParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip0 : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip1 : register(u1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip2 : register(u2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip3 : register(u3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip4 : register(u4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneDepthSampler : register(s5, space0);

groupshared float S[8][8];

float ViewDepth(uint2 pixel) {
    const float d = saturate(sceneDepth.Load(int3(ClampGtaoPixel(int2(pixel), parameters.extent.xy), 0)));
    const float n = parameters.depthRadiusIntensity.x;
    const float f = parameters.depthRadiusIntensity.y;
    if (d == 1.0)
        return f;
    const float z = parameters.projection.x != 0
        ? n / ((1.0 - d) + d * (n / f))
        : n + d * (f - n);
    return clamp(z, n, f);
}

float FilterDepth(float4 z) {
    const float furthest = max(max(z.x, z.y), max(z.z, z.w));
    const float radius = 0.75 * parameters.depthRadiusIntensity.z;
    const float4 delta = z - furthest;
    const float4 weights = saturate((radius + delta) / (kGtaoFalloff * radius));
    return furthest + dot(weights, delta) / dot(weights, 1.0.xxxx);
}

float FilterShared(uint2 lane, uint stride) {
    return FilterDepth(float4(S[lane.y][lane.x], S[lane.y][lane.x + stride],
                              S[lane.y + stride][lane.x], S[lane.y + stride][lane.x + stride]));
}

void CSPrefilterDepths16x16(uint2 id, uint2 lane) {
    const uint2 base = 2u * id;
    const float4 z = float4(ViewDepth(base), ViewDepth(base + uint2(1, 0)),
                            ViewDepth(base + uint2(0, 1)), ViewDepth(base + uint2(1, 1)));
    mip0[base] = z.x;
    mip0[base + uint2(1, 0)] = z.y;
    mip0[base + uint2(0, 1)] = z.z;
    mip0[base + uint2(1, 1)] = z.w;
    float filtered = FilterDepth(z);
    mip1[id] = filtered;
    S[lane.y][lane.x] = filtered;
    GroupMemoryBarrierWithGroupSync();
    if (all((lane & 1u) == 0u)) {
        filtered = FilterShared(lane, 1u);
        mip2[id >> 1u] = filtered;
        S[lane.y][lane.x] = filtered;
    }
    GroupMemoryBarrierWithGroupSync();
    if (all((lane & 3u) == 0u)) {
        filtered = FilterShared(lane, 2u);
        mip3[id >> 2u] = filtered;
        S[lane.y][lane.x] = filtered;
    }
    GroupMemoryBarrierWithGroupSync();
    if (all(lane == 0u))
        mip4[id >> 3u] = FilterShared(lane, 4u);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 lane : SV_GroupThreadID) {
    CSPrefilterDepths16x16(id.xy, lane.xy);
}
