#ifdef SAMPLE_CUBE
TextureCube<float4> sourceTexture : register(t0,space0);
#else
Texture2D<float4> sourceTexture : register(t0,space0);
#endif
SamplerState sourceSampler : register(s0,space0);
cbuffer SampleParams : register(b0,space1) { float4 value; };
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
#ifdef SAMPLE_CUBE
    const float3 directions[6] = {float3(1,0,0),float3(-1,0,0),float3(0,1,0),
                                  float3(0,-1,0),float3(0,0,1),float3(0,0,-1)};
    return sourceTexture.SampleLevel(sourceSampler,directions[(int)value.y],value.x);
#else
    return sourceTexture.SampleLevel(sourceSampler,uv,value.x);
#endif
}
