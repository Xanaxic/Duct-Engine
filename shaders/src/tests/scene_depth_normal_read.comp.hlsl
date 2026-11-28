#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> inputDepth : register(t0, space0);

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
SamplerState inputDepthSampler;
#endif
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> inputNormal : register(t1, space0);

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
SamplerState inputNormalSampler;
#endif
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
RWStructuredBuffer<uint4> Pixels : register(u2, space0);
struct ReadbackData {
    uint4 extent;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<ReadbackData> Readback;
#else
ConstantBuffer<ReadbackData> Readback : register(b0, space1);
#endif

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 p = id.xy;
    if (any(p >= Readback.extent.xy)) return;
    uint4 b = Readback.extent.z != 0u
        ? uint4(floor(inputNormal.Load(int3(p, 0)) * 255.0 + 0.5)) : 0u;
    uint packed = b.r | (b.g << 8u) | (b.b << 16u) | (b.a << 24u);
    float3 value = inputDepth.Load(int3(p, Readback.extent.w)).rgb;
    Pixels[p.y * Readback.extent.x + p.x] = uint4(asuint(value.r), packed, asuint(value.gb));
}
