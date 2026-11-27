cbuffer WireframePushConstants : register(b0, space1) {
    float4x4 model;
    float4 color;
};

float4 main() : SV_Target0 {
    return color;
}
