struct ClusterView {
    float4x4 inverseProjection;
    float4x4 view;
    uint4 grid;   // nx, ny, words/cell, light count
    uint4 extent; // width, height, viewport x, viewport y
    float4 depth; // near, far, perspective flag, log(far/near)
};

struct DispatchOrigin {
    uint4 firstCell;
};

RWStructuredBuffer<uint> lightTable : register(u0, space0);
ConstantBuffer<ClusterView> clusterView : register(b1, space0);
ConstantBuffer<DispatchOrigin> dispatchOrigin : register(b0, space1);

groupshared float4 planes[6];


#define DUCT_CLUSTER_BARRIER() GroupMemoryBarrierWithGroupSync()
#include "light_cluster_mask.inc"

[numthreads(32, 1, 1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    BuildLightMask(group, lane);
}
