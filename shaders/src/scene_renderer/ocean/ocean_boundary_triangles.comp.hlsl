#include "ocean_near_view.hlsli"
#ifdef __spirv__
[[vk::binding(3, 0)]]
#endif
StructuredBuffer<OceanPatch> patches : register(t3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> triangles : register(u4, space0);

groupshared float3 vertices[289];
groupshared uint count;
void EmitTriangle(uint row, float3 a,float3 b,float3 c) {
    float2 lo=min(a.xz,min(b.xz,c.xz)),hi=max(a.xz,max(b.xz,c.xz));
    if(any(hi<nearView.projectedXZ.xy)||any(lo>nearView.projectedXZ.zw)) return;
    uint i; InterlockedAdd(count,1,i);
    triangles[uint2(1+3*i,row)]=float4(a,0);
    triangles[uint2(2+3*i,row)]=float4(b,0);
    triangles[uint2(3+3*i,row)]=float4(c,0);
}
// A row has room for all 512 triangles. No truncation when a wave overturns.
[numthreads(16,16,1)]
void main(uint3 group:SV_GroupID,uint lane:SV_GroupIndex) {
    uint row=group.x;
    if(row>=uint(nearView.eyeAndPatchCount.w)) { if(!lane) triangles[uint2(0,row)]=0; return; }
    if(!lane) count=0;
    OceanPatch p=patches[row];
    for(uint i=lane;i<289;i+=256) vertices[i]=OceanPatchWorld(OceanPatchRest(p,float2(i%17,i/17)));
    GroupMemoryBarrierWithGroupSync();
    uint a=lane%16+17*(lane/16);
    EmitTriangle(row,vertices[a],vertices[a+17],vertices[a+1]);
    EmitTriangle(row,vertices[a+1],vertices[a+17],vertices[a+18]);
    GroupMemoryBarrierWithGroupSync();
    if(!lane) triangles[uint2(0,row)]=float4(count,0,0,0);
}
