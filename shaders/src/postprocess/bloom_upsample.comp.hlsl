#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> coarseColor : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState linearClamp : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputColor : register(u1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> fineColor : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
SamplerState fineSampler;
#endif

struct Parameters { float2 stepUV; uint2 dstExtent; };
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.dstExtent))
        return;
    const float2 uv = (float2(id.xy) + 0.5) / float2(parameters.dstExtent);
    float3 tent = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            const float w = (2 - abs(x)) * (2 - abs(y));
            tent += w * coarseColor.SampleLevel(linearClamp, uv + float2(x, y) * parameters.stepUV, 0).rgb;
        }
    }
    const float3 fine = fineColor.Load(int3(id.xy, 0)).rgb;
    outputColor[id.xy] = float4(clamp(fine + tent * (1.0 / 16.0), 0.0, 65000.0), 1.0);
}
