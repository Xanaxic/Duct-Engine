struct WireframePushConstantsData {
    float4x4 model;
    float4 color;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<WireframePushConstantsData> WireframePushConstants;
#else
ConstantBuffer<WireframePushConstantsData> WireframePushConstants : register(b0, space1);
#endif

float4 main() : SV_Target0 {
    return WireframePushConstants.color;
}
