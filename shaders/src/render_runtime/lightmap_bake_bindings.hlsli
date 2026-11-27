#include "../common/lightmap_bake_constants.inc"

#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<LightmapBakeParameters> parameters : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint4> sceneData : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
RWStructuredBuffer<uint4> workData : register(u1, space0);
