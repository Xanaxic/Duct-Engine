#version 450

// Square grid levels share a view-plane pixel footprint; line filtering uses
// the ground-plane derivatives. See Blender's analytic overlay grid:
// https://github.com/blender/blender/blob/v4.3.0/source/blender/draw/engines/overlay/shaders/overlay_grid_frag.glsl

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
    vec4 cameraPosition;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec2 vGridUV;
layout(location = 2) in vec2 vLocalPlane;
layout(location = 0) out vec4 outColor;

const float kLodCellPixels = 4.0;

vec4 UnpackColor(uint packed) {
    return vec4(
        float(packed & 0xffu),
        float((packed >> 8u) & 0xffu),
        float((packed >> 16u) & 0xffu),
        float((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float GridLineAlpha(float uv, float uvDeriv, float cellSize, float lineWidthPixels) {
    float coord = uv / cellSize;
    float distancePixels = min(fract(coord), 1.0 - fract(coord)) * cellSize / uvDeriv;
    float halfWidth = max(lineWidthPixels, 1.0) * 0.5;
    return (1.0 - smoothstep(halfWidth - 0.5, halfWidth + 0.5, distancePixels)) *
           clamp(lineWidthPixels, 0.0, 1.0);
}

float GridCoverage(vec2 uv, vec2 uvDeriv, float cellSize, float lineWidthPixels) {
    return max(GridLineAlpha(uv.x, uvDeriv.x, cellSize, lineWidthPixels),
               GridLineAlpha(uv.y, uvDeriv.y, cellSize, lineWidthPixels));
}

void main() {
    vec2 uv = vGridUV;
    float safeCellSize = max(pc.spacingFadeLine.x, 0.00001);
    float lineWidthPixels = pc.spacingFadeLine.z;

    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    vec2 uvDeriv = max(abs(dx) + abs(dy), vec2(0.000001));
    vec3 cameraRight = normalize(vec3(pc.viewProjection[0][0], pc.viewProjection[1][0],
                                     pc.viewProjection[2][0]));
    int plane = int(pc.cameraPosition.w);
    vec3 worldDx = plane == 0 ? vec3(dx.x, 0.0, dx.y) :
        plane == 1 ? vec3(dx.x, dx.y, 0.0) : vec3(0.0, dx.y, dx.x);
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
    vec4 minorColor = UnpackColor(pc.packedColors.x);
    vec4 majorColor = UnpackColor(pc.packedColors.y);
    vec4 middleColor = mix(minorColor, majorColor, fineWeight);
    float fineAlpha = max(fine - max(middle, coarse), 0.0) * minorColor.a;
    float middleAlpha = max(middle - coarse, 0.0) * middleColor.a;
    float coarseAlpha = coarse * majorColor.a;
    vec4 color = vec4(minorColor.rgb * fineAlpha + middleColor.rgb * middleAlpha +
                      majorColor.rgb * coarseAlpha, fineAlpha + middleAlpha + coarseAlpha);

    // Isolated axes use the same pixel-width filter as grid lines.
    vec2 axisDistance = abs(uv) / uvDeriv;
    float halfWidth = max(lineWidthPixels, 1.0) * 0.5;
    vec2 axisCoverage = (1.0 - smoothstep(vec2(halfWidth - 0.5),
                                         vec2(halfWidth + 0.5), axisDistance)) *
                        clamp(lineWidthPixels, 0.0, 1.0);
    vec4 xAxis = UnpackColor(pc.packedColors.z);
    vec4 zAxis = UnpackColor(pc.packedColors.w);
    xAxis.a *= axisCoverage.y;
    zAxis.a *= axisCoverage.x;
    color = vec4(xAxis.rgb * xAxis.a, xAxis.a) + color * (1.0 - xAxis.a);
    color = vec4(zAxis.rgb * zAxis.a, zAxis.a) + color * (1.0 - zAxis.a);
    color.rgb /= max(color.a, 0.00001);

    vec3 toCamera = pc.cameraPosition.xyz - vWorldPos;
    float cameraDistance = max(length(toCamera), 0.000001);
    float normalDistance = plane == 0 ? toCamera.y : plane == 1 ? toCamera.z : toCamera.x;
    float horizon = 1.0 - abs(normalDistance) / cameraDistance;
    float grazingOpacity = 1.0 - horizon * horizon * horizon * horizon;
    float distanceOpacity = 1.0 - smoothstep(pc.spacingFadeLine.w, pc.originExtent.w,
                                             cameraDistance);
    color.a *= distanceOpacity * grazingOpacity;
    if (color.a <= 0.001) {
        discard;
    }
    outColor = color;
}
