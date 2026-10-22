#version 450

layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;

layout(set = 2, binding = 1) uniform samplerCube environmentCubemap;

layout(location = 0) in vec3 vDirection;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 direction = normalize(vDirection);
    vec3 color = texture(environmentCubemap, direction).rgb;
    outColor = vec4(max(color, vec3(0.0)), frame.environmentFlags.z != 0u ? 65504.0 : 1.0);
}
