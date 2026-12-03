#include "ocean_common.hlsli"
#include "ocean_macro_surface.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<MacroSurface> surface : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> vertices : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (surface.settings.y <= 0.0) return;
    if (all(id.xy <= kMacroRestTiles))
        vertices[id.xy] = float4(MacroVertex(id.xy, surface, displacement, displacementSampler), 0.0);
}
