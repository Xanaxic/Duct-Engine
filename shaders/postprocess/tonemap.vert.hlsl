struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float2 FullscreenPosition(uint vertexIndex) {
    if (vertexIndex == 0) {
        return float2(-1.0, -1.0);
    }
    if (vertexIndex == 1) {
        return float2(3.0, -1.0);
    }
    return float2(-1.0, 3.0);
}

VertexOutput main(uint vertexIndex : SV_VertexID) {
    const float2 position = FullscreenPosition(vertexIndex);

    VertexOutput output;
    output.position = float4(position, 0.0, 1.0);
    output.uv = position * 0.5 + 0.5;
    return output;
}
