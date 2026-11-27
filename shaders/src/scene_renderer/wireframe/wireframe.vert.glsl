#version 450

layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;

layout(push_constant) uniform WireframePushConstants {
    mat4 model;
    vec4 color;
} pc;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord0;
layout(location = 3) in vec4 inTangent;
layout(location = 4) in vec2 inTexCoord1;
layout(location = 5) in vec4 inColor;

void main() {
    gl_Position = frame.viewProjection * pc.model * vec4(inPosition, 1.0);
}
