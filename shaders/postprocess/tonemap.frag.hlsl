Texture2D sceneColor : register(t0, space0);
SamplerState sceneColorSampler : register(s0, space0);

cbuffer TonemapParams : register(b0, space1) {
    float exposure;
};

float3 AcesFitted(float3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((color * (a * color + b)) / (color * (c * color + d) + e));
}

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    const float3 hdr = sceneColor.Sample(sceneColorSampler, uv).rgb * exposure;
    const float3 ldr = AcesFitted(max(hdr, 0.0.xxx));
    return float4(ldr, 1.0);
}
