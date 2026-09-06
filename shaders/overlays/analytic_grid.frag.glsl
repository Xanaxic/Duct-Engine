#version 450

// Grid: HardPixel godot-infinite-grid infinite_grid_3d.gdshader
//   https://github.com/hardalex/godot-infinite-grid
//   Camera-height decimal LOD, pixel-space line coverage, grazing, edge, far fade.
//   Per-decade retirement is screen-space cell size (not HardPixel's world-space
//   circle around the camera — that draws a visible ring on the ground).
// Axes: Ben Golus Pristine Grid single-line filter (far-field average is 0).
//   https://gist.github.com/bgolus/d49651f52b1dcf82f70421ba922ed064

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
    vec4 cameraPosition;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec2 vGridUV;
layout(location = 2) in vec2 vLocalXZ;
layout(location = 0) out vec4 outColor;

const float kMinLodPower = -3.0;
const float kMaxLodPower = 4.0;
const float kLodRetireEndPixels = 2.0;
const float kLodRetireStartPixels = 8.0;
const float kEdgeFadeStart = 0.0;
const float kEdgeFadeEnd = 1.0;
const float kGrazingFadeStartFactor = 0.052335956;
const float kGrazingFadeEndFactor = 0.34202015;
const float kMajorLineWidth = 0.015;
const float kAxisLineWidth = 0.05;
const vec4 kCenterColor = vec4(0.75, 0.75, 0.75, 0.95);

vec4 UnpackColor(uint packed) {
    return vec4(
        float(packed & 0xffu),
        float((packed >> 8u) & 0xffu),
        float((packed >> 16u) & 0xffu),
        float((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float gridLineAlpha(vec2 uv, float currentCellSize, float lineWidthPixels) {
    vec2 coord = uv / currentCellSize;
    vec2 pixelSize = max(abs(dFdx(coord)) + abs(dFdy(coord)), vec2(0.00001));
    vec2 distanceToLine = min(fract(coord), 1.0 - fract(coord));
    vec2 distancePixels = distanceToLine / pixelSize;
    float halfLineWidthPixels = max(lineWidthPixels, 0.25) * 0.5;
    vec2 coverage = 1.0 - smoothstep(
        vec2(max(halfLineWidthPixels - 0.5, 0.0)),
        vec2(halfLineWidthPixels + 0.5),
        distancePixels);
    return max(coverage.x, coverage.y);
}

// Fade a decade before its cells go subpixel and pixel coverage fills solid.
float lodScreenFade(vec2 uv, float currentCellSize) {
    vec2 coord = uv / currentCellSize;
    vec2 pixelSize = max(abs(dFdx(coord)) + abs(dFdy(coord)), vec2(0.00001));
    float pixelsPerCell = 1.0 / max(max(pixelSize.x, pixelSize.y), 0.00001);
    return smoothstep(kLodRetireEndPixels, kLodRetireStartPixels, pixelsPerCell);
}

vec4 worldAxisColor() {
    float cellSize = max(pc.spacingFadeLine.x, 0.00001);
    vec2 axisUV = vWorldPos.zx / cellSize;
    vec4 uvDDXY = vec4(dFdx(axisUV), dFdy(axisUV));
    vec2 uvDeriv = vec2(length(uvDDXY.xz), length(uvDDXY.yw));
    float axisLineWidth = max(kMajorLineWidth, kAxisLineWidth);
    vec2 drawWidth = clamp(vec2(axisLineWidth), min(uvDeriv, vec2(0.5)), vec2(0.5));
    vec2 axisLineAA = max(uvDeriv, vec2(0.000001)) * 1.5;
    vec2 axisLines = smoothstep(drawWidth + axisLineAA, drawWidth - axisLineAA, abs(axisUV * 2.0));
    axisLines *= clamp(vec2(axisLineWidth) / drawWidth, vec2(0.0), vec2(1.0));
    axisLines = mix(axisLines, vec2(0.0), clamp(uvDeriv * 2.0 - 1.0, 0.0, 1.0));

    vec4 xAxis = UnpackColor(pc.packedColors.z);
    vec4 zAxis = UnpackColor(pc.packedColors.w);
    xAxis = mix(xAxis, kCenterColor, axisLines.y);
    return mix(zAxis * axisLines.y, xAxis, axisLines.x);
}

void main() {
    vec2 uv = vGridUV;
    float safeCellSize = max(pc.spacingFadeLine.x, 0.00001);
    float lineWidthPixels = pc.spacingFadeLine.z;

    float minPower = min(kMinLodPower, kMaxLodPower - 2.0);
    float maxPower = max(kMaxLodPower, minPower + 2.0);
    float minLodCellSize = safeCellSize * pow(10.0, minPower);
    float cameraHeight = abs(pc.cameraPosition.y - pc.originExtent.y);
    float lodDistance = max(cameraHeight, minLodCellSize);
    float currentLodPower = clamp(floor(log(lodDistance / safeCellSize) / log(10.0)),
                                  minPower,
                                  maxPower);

    float currentLodCellSize = safeCellSize * pow(10.0, currentLodPower);
    float nextLodCellSize = currentLodCellSize * 10.0;
    float lodFade = clamp((lodDistance - currentLodCellSize) /
                              max(nextLodCellSize - currentLodCellSize, 0.00001),
                          0.0,
                          1.0);

    float lod0Power = clamp(currentLodPower - 1.0, minPower, maxPower);
    float lod1Power = clamp(currentLodPower, minPower, maxPower);
    float lod2Power = clamp(currentLodPower + 1.0, minPower, maxPower);
    float lod0CellSize = safeCellSize * pow(10.0, lod0Power);
    float lod1CellSize = safeCellSize * pow(10.0, lod1Power);
    float lod2CellSize = safeCellSize * pow(10.0, lod2Power);

    float lod0Alpha = gridLineAlpha(uv, lod0CellSize, lineWidthPixels) *
                      lodScreenFade(uv, lod0CellSize) * (1.0 - lodFade);
    float lod1Alpha = gridLineAlpha(uv, lod1CellSize, lineWidthPixels) *
                      lodScreenFade(uv, lod1CellSize);
    float lod2Alpha = gridLineAlpha(uv, lod2CellSize, lineWidthPixels) *
                      lodScreenFade(uv, lod2CellSize);

    float lod2Visible = lod2Alpha;
    float lod1Visible = lod1Alpha * (1.0 - lod2Visible);
    float lod0Visible = lod0Alpha * (1.0 - lod1Alpha) * (1.0 - lod2Visible);

    vec4 lod0Color = UnpackColor(pc.packedColors.x);
    vec4 lod1Color = mix(UnpackColor(pc.packedColors.y), lod0Color, lodFade);
    vec4 lod2Color = UnpackColor(pc.packedColors.y);

    float lod0LayerAlpha = lod0Visible * lod0Color.a;
    float lod1LayerAlpha = lod1Visible * lod1Color.a;
    float lod2LayerAlpha = lod2Visible * lod2Color.a;
    float lineAlpha = clamp(lod0LayerAlpha + lod1LayerAlpha + lod2LayerAlpha, 0.0, 1.0);
    vec3 lineColor = (lod0Color.rgb * lod0LayerAlpha + lod1Color.rgb * lod1LayerAlpha +
                      lod2Color.rgb * lod2LayerAlpha) /
                     max(lineAlpha, 0.00001);
    vec4 color = vec4(lineColor, lineAlpha);

    vec4 axisColor = worldAxisColor();
    color = color * (1.0 - axisColor.a) + axisColor;

    float halfGridSize = max(pc.originExtent.w, 0.00001);
    vec2 normalizedGridCoord = vLocalXZ / halfGridSize;
    float edgeStart = clamp(kEdgeFadeStart, 0.0, 1.0);
    float edgeEnd = max(clamp(kEdgeFadeEnd, 0.0, 1.0), edgeStart + 0.00001);
    float edgeProgress = clamp((length(normalizedGridCoord) - edgeStart) / (edgeEnd - edgeStart),
                               0.0,
                               1.0);
    float edgeOpacity = 1.0 - edgeProgress;

    vec3 viewDir = normalize(pc.cameraPosition.xyz - vWorldPos);
    float viewFloorFactor = abs(dot(viewDir, vec3(0.0, 1.0, 0.0)));
    float grazingStart = min(kGrazingFadeStartFactor, kGrazingFadeEndFactor);
    float grazingEnd = max(kGrazingFadeStartFactor, kGrazingFadeEndFactor);
    float grazingProgress = 1.0;
    if (grazingEnd - grazingStart > 0.00001) {
        grazingProgress = clamp((viewFloorFactor - grazingStart) / (grazingEnd - grazingStart),
                                0.0,
                                1.0);
    }
    float grazingOpacity = smoothstep(0.0, 1.0, grazingProgress);

    float farClip = max(halfGridSize * 2.0, 0.00001);
    float cameraDistance = length(pc.cameraPosition.xyz - vWorldPos);
    float distanceOpacity =
        1.0 - smoothstep(0.0, 0.5 * farClip, cameraDistance - 0.5 * farClip);

    color.a *= edgeOpacity * distanceOpacity * grazingOpacity;
    if (color.a <= 0.001) {
        discard;
    }
    outColor = color;
}
