cbuffer FrameConstants : register(b0, space0)
{
    float4 tint;
};

Texture2D baseColorTexture : register(t1, space0);
SamplerState baseColorSampler : register(s1, space0);

struct VSInput
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
};

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.position = float4(input.position, 1.0);
    output.uv = input.uv;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target0
{
    return baseColorTexture.Sample(baseColorSampler, input.uv) * tint;
}
