// Dear ImGui fragment shader for the Duct RHI D3D12 backend.

Texture2D uiTexture : register(t0, space0);
SamplerState uiSampler : register(s0, space0);

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

float4 main(PixelInput input) : SV_Target0 {
    return input.color * uiTexture.Sample(uiSampler, input.uv);
}
