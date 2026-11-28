struct WorldLinePushConstantsData {
    float4x4 viewProjection;
    float4 boundsMin;
    float4 boundsMax;
    float4 color;
    float4 viewport;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<WorldLinePushConstantsData> WorldLinePushConstants;
#else
ConstantBuffer<WorldLinePushConstantsData> WorldLinePushConstants : register(b0, space0);
#endif

float4 main() : SV_Target {
    return WorldLinePushConstants.color;
}
