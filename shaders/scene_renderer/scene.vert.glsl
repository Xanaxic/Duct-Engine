#version 450

// Frame uniform buffer (set=0, binding=0)
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 viewProjection;
} frame;

// Per-draw push constant
layout(push_constant) uniform ModelPushConstant {
    mat4 model;
} pc;

// Vertex attributes (matching StaticMeshVertex layout)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord0;
layout(location = 3) in vec4 inTangent;

layout(location = 0) out vec2 vUV;

void main() {
    vUV = inTexCoord0;
    gl_Position = frame.viewProjection * pc.model * vec4(inPosition, 1.0);
}
