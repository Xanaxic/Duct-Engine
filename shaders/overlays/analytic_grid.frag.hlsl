cbuffer AnalyticGridPushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 originExtent;
    float4 spacingFadeLine;
    uint4 packedColors;
    float4 cameraPosition;
};

struct PixelInput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float2 gridUV : TEXCOORD1;
    float2 localXZ : TEXCOORD2;
};

static const float kMinLodPower = -3.0;
static const float kMaxLodPower = 4.0;
static const float kLodRetireEndPixels = 2.0;
static const float kLodRetireStartPixels = 8.0;
static const float kEdgeFadeStart = 0.0;
static const float kEdgeFadeEnd = 1.0;
static const float kGrazingFadeStartFactor = 0.052335956;
static const float kGrazingFadeEndFactor = 0.34202015;
static const float kMajorLineWidth = 0.015;
static const float kAxisLineWidth = 0.05;
static const float4 kCenterColor = float4(0.75, 0.75, 0.75, 0.95);

float4 UnpackColor(uint packed) {
    return float4(
        (float)(packed & 0xffu),
        (float)((packed >> 8u) & 0xffu),
        (float)((packed >> 16u) & 0xffu),
        (float)((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float GridLineAlpha(float2 uv, float currentCellSize, float lineWidthPixels) {
    const float2 coord = uv / currentCellSize;
    const float2 pixelSize = max(abs(ddx(coord)) + abs(ddy(coord)), float2(0.00001, 0.00001));
    const float2 distanceToLine = min(frac(coord), 1.0 - frac(coord));
    const float2 distancePixels = distanceToLine / pixelSize;
    const float halfLineWidthPixels = max(lineWidthPixels, 0.25) * 0.5;
    const float2 coverage =
        1.0 - smoothstep(max(halfLineWidthPixels - 0.5, 0.0), halfLineWidthPixels + 0.5,
                         distancePixels);
    return max(coverage.x, coverage.y);
}

float LodScreenFade(float2 uv, float currentCellSize) {
    const float2 coord = uv / currentCellSize;
    const float2 pixelSize = max(abs(ddx(coord)) + abs(ddy(coord)), float2(0.00001, 0.00001));
    const float pixelsPerCell = 1.0 / max(max(pixelSize.x, pixelSize.y), 0.00001);
    return smoothstep(kLodRetireEndPixels, kLodRetireStartPixels, pixelsPerCell);
}

float4 WorldAxisColor(float3 worldPos) {
    const float cellSize = max(spacingFadeLine.x, 0.00001);
    const float2 axisUV = worldPos.zx / cellSize;
    const float4 uvDDXY = float4(ddx(axisUV), ddy(axisUV));
    const float2 uvDeriv = float2(length(uvDDXY.xz), length(uvDDXY.yw));
    const float axisLineWidth = max(kMajorLineWidth, kAxisLineWidth);
    const float2 drawWidth = clamp(axisLineWidth, min(uvDeriv, 0.5), 0.5);
    const float2 axisLineAA = max(uvDeriv, 0.000001) * 1.5;
    float2 axisLines =
        smoothstep(drawWidth + axisLineAA, drawWidth - axisLineAA, abs(axisUV * 2.0));
    axisLines *= saturate(axisLineWidth / drawWidth);
    axisLines = lerp(axisLines, 0.0, saturate(uvDeriv * 2.0 - 1.0));

    float4 xAxis = UnpackColor(packedColors.z);
    const float4 zAxis = UnpackColor(packedColors.w);
    xAxis = lerp(xAxis, kCenterColor, axisLines.y);
    return lerp(zAxis * axisLines.y, xAxis, axisLines.x);
}

float4 main(PixelInput input) : SV_Target {
    const float2 uv = input.gridUV;
    const float safeCellSize = max(spacingFadeLine.x, 0.00001);
    const float lineWidthPixels = spacingFadeLine.z;

    const float minPower = min(kMinLodPower, kMaxLodPower - 2.0);
    const float maxPower = max(kMaxLodPower, minPower + 2.0);
    const float minLodCellSize = safeCellSize * pow(10.0, minPower);
    const float cameraHeight = abs(cameraPosition.y - originExtent.y);
    const float lodDistance = max(cameraHeight, minLodCellSize);
    const float currentLodPower =
        clamp(floor(log(lodDistance / safeCellSize) / log(10.0)), minPower, maxPower);

    const float currentLodCellSize = safeCellSize * pow(10.0, currentLodPower);
    const float nextLodCellSize = currentLodCellSize * 10.0;
    const float lodFade = saturate((lodDistance - currentLodCellSize) /
                                  max(nextLodCellSize - currentLodCellSize, 0.00001));

    const float lod0Power = clamp(currentLodPower - 1.0, minPower, maxPower);
    const float lod1Power = clamp(currentLodPower, minPower, maxPower);
    const float lod2Power = clamp(currentLodPower + 1.0, minPower, maxPower);
    const float lod0CellSize = safeCellSize * pow(10.0, lod0Power);
    const float lod1CellSize = safeCellSize * pow(10.0, lod1Power);
    const float lod2CellSize = safeCellSize * pow(10.0, lod2Power);

    const float lod0Alpha = GridLineAlpha(uv, lod0CellSize, lineWidthPixels) *
                            LodScreenFade(uv, lod0CellSize) * (1.0 - lodFade);
    const float lod1Alpha = GridLineAlpha(uv, lod1CellSize, lineWidthPixels) *
                            LodScreenFade(uv, lod1CellSize);
    const float lod2Alpha = GridLineAlpha(uv, lod2CellSize, lineWidthPixels) *
                            LodScreenFade(uv, lod2CellSize);

    const float lod2Visible = lod2Alpha;
    const float lod1Visible = lod1Alpha * (1.0 - lod2Visible);
    const float lod0Visible = lod0Alpha * (1.0 - lod1Alpha) * (1.0 - lod2Visible);

    const float4 lod0Color = UnpackColor(packedColors.x);
    const float4 lod1Color = lerp(UnpackColor(packedColors.y), lod0Color, lodFade);
    const float4 lod2Color = UnpackColor(packedColors.y);

    const float lod0LayerAlpha = lod0Visible * lod0Color.a;
    const float lod1LayerAlpha = lod1Visible * lod1Color.a;
    const float lod2LayerAlpha = lod2Visible * lod2Color.a;
    const float lineAlpha = saturate(lod0LayerAlpha + lod1LayerAlpha + lod2LayerAlpha);
    const float3 lineColor = (lod0Color.rgb * lod0LayerAlpha + lod1Color.rgb * lod1LayerAlpha +
                              lod2Color.rgb * lod2LayerAlpha) /
                             max(lineAlpha, 0.00001);
    float4 color = float4(lineColor, lineAlpha);

    const float4 axisColor = WorldAxisColor(input.worldPos);
    color = color * (1.0 - axisColor.a) + axisColor;

    const float halfGridSize = max(originExtent.w, 0.00001);
    const float2 normalizedGridCoord = input.localXZ / halfGridSize;
    const float edgeStart = saturate(kEdgeFadeStart);
    const float edgeEnd = max(saturate(kEdgeFadeEnd), edgeStart + 0.00001);
    const float edgeProgress =
        saturate((length(normalizedGridCoord) - edgeStart) / (edgeEnd - edgeStart));
    const float edgeOpacity = 1.0 - edgeProgress;

    const float3 viewDir = normalize(cameraPosition.xyz - input.worldPos);
    const float viewFloorFactor = abs(dot(viewDir, float3(0.0, 1.0, 0.0)));
    const float grazingStart = min(kGrazingFadeStartFactor, kGrazingFadeEndFactor);
    const float grazingEnd = max(kGrazingFadeStartFactor, kGrazingFadeEndFactor);
    float grazingProgress = 1.0;
    if (grazingEnd - grazingStart > 0.00001) {
        grazingProgress = saturate((viewFloorFactor - grazingStart) / (grazingEnd - grazingStart));
    }
    const float grazingOpacity = smoothstep(0.0, 1.0, grazingProgress);

    const float farClip = max(halfGridSize * 2.0, 0.00001);
    const float cameraDistance = length(cameraPosition.xyz - input.worldPos);
    const float distanceOpacity =
        1.0 - smoothstep(0.0, 0.5 * farClip, cameraDistance - 0.5 * farClip);

    color.a *= edgeOpacity * distanceOpacity * grazingOpacity;
    clip(color.a - 0.001);
    return color;
}
