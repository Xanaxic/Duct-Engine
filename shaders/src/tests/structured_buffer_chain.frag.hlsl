StructuredBuffer<uint4> Records : register(t0, space0);

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    return float4(Records[input.uv.x >= 0.5 ? 1 : 0]) / 255.0;
}
