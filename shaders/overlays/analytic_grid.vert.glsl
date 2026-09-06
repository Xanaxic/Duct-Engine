#version 450

// Packt 3D Graphics Rendering Cookbook 2nd Ed. Grid.vert
// + HardPixel godot-infinite-grid camera-following 6-vertex plane.
// XZ ground, Y-up. Draw(6), no vertex buffer.

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
    vec4 cameraPosition;
} pc;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec2 vGridUV;
layout(location = 2) out vec2 vLocalXZ;

const vec2 kVertices[6] = vec2[](
    vec2(-1.0, -1.0),
    vec2(1.0, -1.0),
    vec2(1.0, 1.0),
    vec2(1.0, 1.0),
    vec2(-1.0, 1.0),
    vec2(-1.0, -1.0)
);

void main() {
    vec2 corner = kVertices[gl_VertexIndex];
    float halfGridSize = pc.originExtent.w;
    vec3 worldPos = vec3(
        pc.originExtent.x + corner.x * halfGridSize,
        pc.originExtent.y,
        pc.originExtent.z + corner.y * halfGridSize);

    vWorldPos = worldPos;
    vGridUV = worldPos.xz;
    vLocalXZ = worldPos.xz - pc.cameraPosition.xz;
    gl_Position = pc.viewProjection * vec4(worldPos, 1.0);
}
