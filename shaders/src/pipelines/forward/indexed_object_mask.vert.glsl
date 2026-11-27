#version 450

layout(push_constant) uniform SelectionMeshPushConstants {
    mat4 viewProjection;
    mat4 worldFromLocal;
} pc;

layout(location = 0) in vec3 inPosition;

void main() {
    gl_Position = pc.viewProjection * pc.worldFromLocal * vec4(inPosition, 1.0);
}
