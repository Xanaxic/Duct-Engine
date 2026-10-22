cbuffer SceneFrameUniforms : register(b0, space0) {
    column_major float4x4 viewProjection;
    column_major float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};
TextureCube environmentCubemap : register(t1, space2);
SamplerState environmentCubemapSampler : register(s1, space2);

struct PixelInput {
    float4 position : SV_Position;
    float3 direction : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    const float3 normalizedDirection = normalize(input.direction);
    const float3 color = environmentCubemap.Sample(environmentCubemapSampler, normalizedDirection).rgb;
    return float4(max(color, 0.0.xxx), environmentFlags.z != 0u ? 65504.0 : 1.0);
}
