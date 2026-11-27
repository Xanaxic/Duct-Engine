#version 450
#extension GL_GOOGLE_include_directive : require

layout(push_constant) uniform WorldLinePushConstants {
    mat4 viewProjection;
    vec4 boundsMin;
    vec4 boundsMax;
    vec4 color;
    vec4 viewport;
} pc;

#define float2 vec2
#define float3 vec3
#define float4 vec4
#define DuctLerp mix
#include "world_line.inc"

void main() {
    uint vertex = uint(gl_VertexIndex);
    uint edge = vertex / 6;
    vec3 corner = BoxCorner(edge);
    bool segment = pc.viewport.z != 0;
    vec3 start = segment ? pc.boundsMin.xyz : mix(pc.boundsMin.xyz, pc.boundsMax.xyz, corner);
    vec3 end = segment ? pc.boundsMax.xyz :
                         mix(pc.boundsMin.xyz, pc.boundsMax.xyz, corner + BoxEdgeAxis(edge));
    vec4 a = pc.viewProjection * vec4(start, 1);
    vec4 b = pc.viewProjection * vec4(end, 1);
    gl_Position = WorldLinePosition(a, b, vertex % 6, pc.viewport.xy, pc.boundsMin.w);
}
