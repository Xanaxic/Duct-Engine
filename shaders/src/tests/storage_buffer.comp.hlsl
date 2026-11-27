// RHI contract fixture: sampled input, structured read/write output and push constants.
struct Parameters {
    uint baseValue;
    uint accumulate;
    uint count;
    uint padding;
};

#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint4> outputValues : register(u0, space0);

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> inputTexture : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState inputSampler : register(s1, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= parameters.count) {
        return;
    }
    uint sampled = (uint)round(inputTexture.SampleLevel(inputSampler, float2(0.5, 0.5), 0).r * 255.0);
    uint4 value = uint4(id.x * 3 + parameters.baseValue, sampled, id.x ^ 0x5a5a, 0xc0decafe);
    outputValues[id.x] = parameters.accumulate != 0 ? outputValues[id.x] + value : value;
}
