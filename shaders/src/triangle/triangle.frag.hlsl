struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 color : COLOR0;
};

float4 main(PixelInput input) : SV_Target0 {
    return float4(input.color, 1.0);
}
