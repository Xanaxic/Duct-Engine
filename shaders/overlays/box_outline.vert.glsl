#version 450
#extension GL_GOOGLE_include_directive : require

layout(push_constant) uniform BoxOutlinePushConstants {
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
#include "box_outline.inc"

void main() {
    uint vertex = uint(gl_VertexIndex);
    uint edge = vertex / 6;
    vec3 corner = BoxCorner(edge);
    vec4 a = pc.viewProjection * vec4(mix(pc.boundsMin.xyz, pc.boundsMax.xyz, corner), 1);
    vec4 b = pc.viewProjection * vec4(mix(pc.boundsMin.xyz, pc.boundsMax.xyz,
                                        corner + BoxEdgeAxis(edge)), 1);
    gl_Position = BoxLinePosition(a, b, vertex % 6, pc.viewport.xy, pc.boundsMin.w);
}
