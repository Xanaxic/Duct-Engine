#version 450

layout(push_constant) uniform AnalyticGridPushConstants {
    mat4 viewProjection;
    vec4 originExtent;
    vec4 spacingFadeLine;
    uvec4 packedColors;
} pc;

layout(location = 0) out vec3 vWorldPosition;

const vec2 kCorners[6] = vec2[](
    vec2(-1.0, -1.0),
    vec2(1.0, -1.0),
    vec2(1.0, 1.0),
    vec2(-1.0, -1.0),
    vec2(1.0, 1.0),
    vec2(-1.0, 1.0)
);

void main() {
    vec2 corner = kCorners[gl_VertexIndex] * pc.originExtent.w;
    vec3 worldPosition =
        vec3(pc.originExtent.x + corner.x, pc.originExtent.y, pc.originExtent.z + corner.y);

    vWorldPosition = worldPosition;
    gl_Position = pc.viewProjection * vec4(worldPosition, 1.0);
}
