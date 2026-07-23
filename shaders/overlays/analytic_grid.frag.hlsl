cbuffer AnalyticGridPushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 originExtent;
    float4 spacingFadeLine;
    uint4 packedColors;
};

struct PixelInput {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
};

float4 UnpackColor(uint packed) {
    return float4(
        (float)(packed & 0xffu),
        (float)((packed >> 8u) & 0xffu),
        (float)((packed >> 16u) & 0xffu),
        (float)((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float GridMask(float2 position, float spacing, float widthPixels) {
    const float2 coord = position / spacing;
    const float2 derivative = max(fwidth(coord), float2(0.000001, 0.000001));
    const float2 cell = abs(frac(coord - 0.5) - 0.5) / derivative;
    const float distanceToLine = min(cell.x, cell.y);
    return 1.0 - saturate(distanceToLine - (widthPixels * 0.5));
}

float AxisMask(float coordinate, float widthPixels) {
    const float derivative = max(fwidth(coordinate), 0.000001);
    const float distanceToAxis = abs(coordinate) / derivative;
    return 1.0 - saturate(distanceToAxis - (widthPixels * 0.5));
}

float4 main(PixelInput input) : SV_Target {
    const float2 position = input.worldPosition.xz;
    const float minor = GridMask(position, spacingFadeLine.x, spacingFadeLine.z);
    const float major = GridMask(position, spacingFadeLine.y, spacingFadeLine.z);
    const float axisX = AxisMask(position.y, spacingFadeLine.z);
    const float axisZ = AxisMask(position.x, spacingFadeLine.z);

    float4 color = UnpackColor(packedColors.x);
    color = lerp(color, UnpackColor(packedColors.y), major);
    color = lerp(color, UnpackColor(packedColors.w), axisZ);
    color = lerp(color, UnpackColor(packedColors.z), axisX);

    const float lineAlpha = max(max(minor, major), max(axisX, axisZ));
    const float distanceFromOrigin = length(position - originExtent.xz);
    const float fade = 1.0 - smoothstep(spacingFadeLine.w, originExtent.w, distanceFromOrigin);
    const float alpha = color.a * lineAlpha * fade;
    clip(alpha - 0.001);
    return float4(color.rgb, alpha);
}
