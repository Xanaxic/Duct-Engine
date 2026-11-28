struct AnalyticGridPushConstantsData {
    float4x4 viewProjection;
    float4 originExtent;
    float4 spacingFadeLine;
    uint4 packedColors;
    float4 cameraPosition;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<AnalyticGridPushConstantsData> AnalyticGridPushConstants;
#else
ConstantBuffer<AnalyticGridPushConstantsData> AnalyticGridPushConstants : register(b0, space0);
#endif

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float3 worldPos : TEXCOORD0;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    float2 gridUV : TEXCOORD1;
#ifdef __spirv__
[[vk::location(2)]]
#endif
    float2 localPlane : TEXCOORD2;
};

static const float kLodCellPixels = 4.0;

float4 UnpackColor(uint packed) {
    return float4(
        float(packed & 0xffu),
        float((packed >> 8u) & 0xffu),
        float((packed >> 16u) & 0xffu),
        float((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float GridLineAlpha(float uv, float uvDeriv, float cellSize, float lineWidthPixels) {
    float coord = uv / cellSize;
    float distancePixels = min(frac(coord), 1.0 - frac(coord)) * cellSize / uvDeriv;
    float halfWidth = max(lineWidthPixels, 1.0) * 0.5;
    return (1.0 - smoothstep(halfWidth - 0.5, halfWidth + 0.5, distancePixels)) *
           clamp(lineWidthPixels, 0.0, 1.0);
}

float GridCoverage(float2 uv, float2 uvDeriv, float cellSize, float lineWidthPixels) {
    return max(GridLineAlpha(uv.x, uvDeriv.x, cellSize, lineWidthPixels),
               GridLineAlpha(uv.y, uvDeriv.y, cellSize, lineWidthPixels));
}

float4 main(PixelInput input) : SV_Target {
    float2 uv = input.gridUV;
    float safeCellSize = max(AnalyticGridPushConstants.spacingFadeLine.x, 0.00001);
    float lineWidthPixels = AnalyticGridPushConstants.spacingFadeLine.z;

    float2 dx = ddx(uv);
    float2 dy = ddy(uv);
    float2 uvDeriv = max(abs(dx) + abs(dy), float2(0.000001, 0.000001));
    float3 cameraRight = normalize(float3(AnalyticGridPushConstants.viewProjection[0][0], AnalyticGridPushConstants.viewProjection[0][1],
                                     AnalyticGridPushConstants.viewProjection[0][2]));
    const int plane = int(AnalyticGridPushConstants.cameraPosition.w);
    float3 worldDx = plane == 0 ? float3(dx.x, 0.0, dx.y) :
        plane == 1 ? float3(dx.x, dx.y, 0.0) : float3(0.0, dx.y, dx.x);
    float pixelFootprint = max(abs(dot(worldDx, cameraRight)), 0.000001);
    float resolution = pixelFootprint * kLodCellPixels;
    float level = max(ceil(log(resolution / safeCellSize) / log(10.0)), 0.0);
    float cellSize = safeCellSize * pow(10.0, level);
    float previousSize = level > 0.0 ? cellSize * 0.1 : 0.0;
    float fineWeight = clamp((cellSize - resolution) / (cellSize - previousSize), 0.0, 1.0);
    fineWeight = fineWeight * fineWeight * fineWeight;

    float fine = GridCoverage(uv, uvDeriv, cellSize, lineWidthPixels) * fineWeight;
    float middle = GridCoverage(uv, uvDeriv, cellSize * 10.0, lineWidthPixels);
    float coarse = GridCoverage(uv, uvDeriv, cellSize * 100.0, lineWidthPixels);
    float4 minorColor = UnpackColor(AnalyticGridPushConstants.packedColors.x);
    float4 majorColor = UnpackColor(AnalyticGridPushConstants.packedColors.y);
    float4 middleColor = lerp(minorColor, majorColor, fineWeight);
    float fineAlpha = max(fine - max(middle, coarse), 0.0) * minorColor.a;
    float middleAlpha = max(middle - coarse, 0.0) * middleColor.a;
    float coarseAlpha = coarse * majorColor.a;
    float4 color = float4(minorColor.rgb * fineAlpha + middleColor.rgb * middleAlpha +
                      majorColor.rgb * coarseAlpha, fineAlpha + middleAlpha + coarseAlpha);

    // Isolated axes use the same pixel-width filter as grid lines.
    float2 axisDistance = abs(uv) / uvDeriv;
    float halfWidth = max(lineWidthPixels, 1.0) * 0.5;
    float2 axisCoverage = (1.0 - smoothstep(float2(halfWidth - 0.5, halfWidth - 0.5),
                                         float2(halfWidth + 0.5, halfWidth + 0.5), axisDistance)) *
                        clamp(lineWidthPixels, 0.0, 1.0);
    float4 xAxis = UnpackColor(AnalyticGridPushConstants.packedColors.z);
    float4 zAxis = UnpackColor(AnalyticGridPushConstants.packedColors.w);
    xAxis.a *= axisCoverage.y;
    zAxis.a *= axisCoverage.x;
    color = float4(xAxis.rgb * xAxis.a, xAxis.a) + color * (1.0 - xAxis.a);
    color = float4(zAxis.rgb * zAxis.a, zAxis.a) + color * (1.0 - zAxis.a);
    color.rgb /= max(color.a, 0.00001);

    float3 toCamera = AnalyticGridPushConstants.cameraPosition.xyz - input.worldPos;
    float cameraDistance = max(length(toCamera), 0.000001);
    float normalDistance = plane == 0 ? toCamera.y : plane == 1 ? toCamera.z : toCamera.x;
    float horizon = 1.0 - abs(normalDistance) / cameraDistance;
    float grazingOpacity = 1.0 - horizon * horizon * horizon * horizon;
    float distanceOpacity = 1.0 - smoothstep(AnalyticGridPushConstants.spacingFadeLine.w, AnalyticGridPushConstants.originExtent.w,
                                             cameraDistance);
    color.a *= distanceOpacity * grazingOpacity;
    clip(color.a - 0.001);
    return color;
}
