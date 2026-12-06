#include "../scene_renderer/ocean/ocean_near_view.hlsli"
#ifdef __spirv__
[[vk::binding(3,0)]]
#endif
StructuredBuffer<OceanPatch> patches : register(t3,space0);
#ifdef __spirv__
[[vk::binding(4,0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> positions : register(u4,space0);

// Capture the actual draw stream before projection, without near-plane binning or parity.
[numthreads(17,17,1)]
void main(uint3 g:SV_GroupID,uint3 local:SV_GroupThreadID) {
    positions[uint2(local.y*17+local.x,g.x)]=float4(OceanPatchWorld(OceanPatchRest(patches[g.x],local.xy)),1);
}
