#version 450

layout(push_constant) uniform BoxOutlinePushConstants {
    mat4 viewProjection;
    vec4 boundsMin;
    vec4 boundsMax;
    vec4 color;
    vec4 viewport;
} pc;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = pc.color;
}
