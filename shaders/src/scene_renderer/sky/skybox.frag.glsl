#version 450

layout(set = 2, binding = 1) uniform samplerCube environmentCubemap;

layout(location = 0) in vec3 vDirection;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 direction = normalize(vDirection);
    vec3 color = texture(environmentCubemap, direction).rgb;
    outColor = vec4(max(color, vec3(0.0)), 1.0);
}
