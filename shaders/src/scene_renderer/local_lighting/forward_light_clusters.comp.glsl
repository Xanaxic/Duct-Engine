#version 450
#extension GL_GOOGLE_include_directive : require

layout(local_size_x = 32) in;
layout(set = 0, binding = 0) buffer LightTable { uint lightTable[]; };
layout(set = 0, binding = 1) uniform ClusterView {
    mat4 inverseProjection;
    mat4 view;
    uvec4 grid;
    uvec4 extent;
    vec4 depth;
} clusterView;
layout(push_constant) uniform DispatchOrigin { uvec4 firstCell; } dispatchOrigin;
shared vec4 planes[6];

#define float2 vec2
#define float3 vec3
#define float4 vec4
#define uint3 uvec3
#define asfloat uintBitsToFloat
#define mul(m, v) ((m) * (v))
#define lerp mix
#define DUCT_CLUSTER_BARRIER() barrier()
#include "light_cluster_mask.inc"

void main() {
    BuildLightMask(gl_WorkGroupID, gl_LocalInvocationIndex);
}
