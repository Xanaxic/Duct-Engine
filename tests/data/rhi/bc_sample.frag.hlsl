#ifdef SAMPLE_CUBE
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
TextureCube<float4> sourceTexture : register(t0,space0);
#else
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceTexture : register(t0,space0);
#endif
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceSampler : register(s0,space0);
struct SampleParamsData {
    float4 value;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<SampleParamsData> SampleParams;
#else
ConstantBuffer<SampleParamsData> SampleParams : register(b0,space1);
#endif
struct Input {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};

float4 main(Input input) : SV_Target0 {
#ifdef SAMPLE_CUBE
    const float3 directions[6] = {float3(1,0,0),float3(-1,0,0),float3(0,1,0),
                                  float3(0,-1,0),float3(0,0,1),float3(0,0,-1)};
    return sourceTexture.SampleLevel(sourceSampler,directions[(int)SampleParams.value.y],SampleParams.value.x);
#else
    return sourceTexture.SampleLevel(sourceSampler,input.uv,SampleParams.value.x);
#endif
}
