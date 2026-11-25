#version 450
#extension GL_GOOGLE_include_directive : require
#define DUCT_DITHER_FLOAT2 vec2
#define DUCT_DITHER_FLOAT3 vec3
#define DUCT_DITHER_FRACT fract
#include "tonemap_dither.inc"

layout(set = 0, binding = 0) uniform sampler2D u_sceneColor;

layout(std430) layout(set = 0, binding = 1) readonly buffer exposureData { uint words[]; } e;

layout(push_constant) uniform TonemapParams {
    uint applyDisplayTransform;
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 aces_fitted(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

void main() {
    vec3 inputColor = texture(u_sceneColor, v_uv).rgb;
    vec3 ldr = u_params.applyDisplayTransform != 0u
        ? TonemapDither(aces_fitted(max(inputColor * uintBitsToFloat(e.words[1025]), vec3(0.0))),
                        gl_FragCoord.xy)
        : inputColor;
    out_color = vec4(ldr, 1.0);
}
