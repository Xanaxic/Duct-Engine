cbuffer BoxOutlinePushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 boundsMin;
    float4 boundsMax;
    float4 color;
    float4 viewport;
};

float4 main() : SV_Target {
    return color;
}
