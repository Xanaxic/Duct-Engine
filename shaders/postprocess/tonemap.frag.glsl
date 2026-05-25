#version 450

layout(set = 0, binding = 0) uniform sampler2D u_sceneColor;

layout(push_constant) uniform TonemapParams {
    float exposure;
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
    vec3 hdr = texture(u_sceneColor, v_uv).rgb * u_params.exposure;
    vec3 ldr = aces_fitted(max(hdr, vec3(0.0)));
    out_color = vec4(ldr, 1.0);
}
