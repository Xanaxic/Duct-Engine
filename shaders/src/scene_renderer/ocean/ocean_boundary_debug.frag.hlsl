#include "ocean_boundary_topology.hlsli"
struct Display {float4 mode;};
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<Display> nearView : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> coverage : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState coverageSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceTag : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState interfaceTagSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceDepth : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState interfaceDepthSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> opaqueDepth : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState opaqueDepthSampler : register(s4, space0);

float4 main(float4 position:SV_Position):SV_Target0 {
    uint3 t=uint3(position.xy,0);
    float c=nearView.mode.x<0?coverage.Load(t):nearView.mode.x;
    uint tag=uint(round(255*interfaceTag.Load(t)));
    OceanPath p=ClassifyOceanPath(c,tag,interfaceDepth.Load(t),opaqueDepth.Load(t));
    return float4(OceanBoundaryColor(uint(nearView.mode.y),c,tag,p),1);
}
