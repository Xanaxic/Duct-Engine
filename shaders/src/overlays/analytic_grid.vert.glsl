#version 450

// Packt 3D Graphics Rendering Cookbook 2nd Ed. Grid.vert
// + HardPixel godot-infinite-grid camera-following 6-vertex plane.
// Axis-aligned plane. Draw(6), no vertex buffer.

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
    vec4 cameraPosition;
} pc;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec2 vGridUV;
layout(location = 2) out vec2 vLocalPlane;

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
    int plane = int(pc.cameraPosition.w);
    vec2 offset = corner * halfGridSize;
    vec3 worldPos = pc.originExtent.xyz + (plane == 0 ? vec3(offset.x, 0.0, offset.y) :
        plane == 1 ? vec3(offset.x, offset.y, 0.0) : vec3(0.0, offset.y, offset.x));
    vec2 gridUV = plane == 0 ? worldPos.xz : plane == 1 ? worldPos.xy : worldPos.zy;
    vec2 cameraUV = plane == 0 ? pc.cameraPosition.xz :
        plane == 1 ? pc.cameraPosition.xy : pc.cameraPosition.zy;

    vWorldPos = worldPos;
    vGridUV = gridUV;
    vLocalPlane = gridUV - cameraUV;
    gl_Position = pc.viewProjection * vec4(worldPos, 1.0);
}
