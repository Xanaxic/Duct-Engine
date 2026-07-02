#version 450

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
} pc;

layout(location = 0) in vec3 vWorldPosition;
layout(location = 0) out vec4 outColor;

vec4 UnpackColor(uint packed) {
    return vec4(
        float(packed & 0xffu),
        float((packed >> 8u) & 0xffu),
        float((packed >> 16u) & 0xffu),
        float((packed >> 24u) & 0xffu)
    ) / 255.0;
}

float GridMask(vec2 position, float spacing, float widthPixels) {
    vec2 coord = position / spacing;
    vec2 derivative = max(fwidth(coord), vec2(0.000001));
    vec2 cell = abs(fract(coord - 0.5) - 0.5) / derivative;
    float distanceToLine = min(cell.x, cell.y);
    return 1.0 - clamp(distanceToLine - (widthPixels * 0.5), 0.0, 1.0);
}

float AxisMask(float coordinate, float widthPixels) {
    float derivative = max(fwidth(coordinate), 0.000001);
    float distanceToAxis = abs(coordinate) / derivative;
    return 1.0 - clamp(distanceToAxis - (widthPixels * 0.5), 0.0, 1.0);
}

void main() {
    vec2 position = vWorldPosition.xz;
    float minor = GridMask(position, pc.spacingFadeLine.x, pc.spacingFadeLine.z);
    float major = GridMask(position, pc.spacingFadeLine.y, pc.spacingFadeLine.z);
    float axisX = AxisMask(position.y, pc.spacingFadeLine.z);
    float axisZ = AxisMask(position.x, pc.spacingFadeLine.z);

    vec4 color = UnpackColor(pc.packedColors.x);
    color = mix(color, UnpackColor(pc.packedColors.y), major);
    color = mix(color, UnpackColor(pc.packedColors.w), axisZ);
    color = mix(color, UnpackColor(pc.packedColors.z), axisX);

    float lineAlpha = max(max(minor, major), max(axisX, axisZ));
    float distanceFromOrigin = length(position - pc.originExtent.xz);
    float fade = 1.0 - smoothstep(pc.spacingFadeLine.w, pc.originExtent.w, distanceFromOrigin);
    float alpha = color.a * lineAlpha * fade;
    if (alpha <= 0.001) {
        discard;
    }
    outColor = vec4(color.rgb, alpha);
}
