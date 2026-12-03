#include "ocean_common.hlsli"
#include "ocean_macro_surface.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<MacroSurface> surface : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> vertices : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState verticesSampler : register(s0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32ui")]]
#endif
RWTexture2DArray<uint> macroGrid : register(u1);

void Scatter(uint2 id, float3 a, float3 b, float3 c) {
    // A triangle lies in its XZ bounding rectangle, and its affine height
    // is bounded by the highest vertex even if another sheet folds over it.
    const float2 low = (min(a.xz, min(b.xz, c.xz)) - surface.anchor.xy) / kMacroCell;
    const float2 high = (max(a.xz, max(b.xz, c.xz)) - surface.anchor.xy) / kMacroCell;
    const int2 begin = max(int2(floor(low)), 0);
    const int2 end = min(int2(floor(high)), int(kMacroTiles) - 1);
    const uint height = OrderedHeight(max(a.y, max(b.y, c.y)));
    for (int y = begin.y; y <= end.y; ++y) {
        for (int x = begin.x; x <= end.x; ++x) {
            InterlockedMax(macroGrid[uint3(x, y, 0)], height);
            InterlockedMin(macroGrid[uint3(x, y, 1)], id.x);
            InterlockedMin(macroGrid[uint3(x, y, 2)], id.y);
            InterlockedMax(macroGrid[uint3(x, y, 3)], id.x);
            InterlockedMax(macroGrid[uint3(x, y, 4)], id.y);
        }
    }
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (surface.settings.y <= 0.0) return;
    const float3 a = vertices.Load(int3(id.xy, 0)).xyz;
    const float3 b = vertices.Load(int3(id.xy + uint2(1, 0), 0)).xyz;
    const float3 c = vertices.Load(int3(id.xy + uint2(0, 1), 0)).xyz;
    const float3 d = vertices.Load(int3(id.xy + 1, 0)).xyz;
    Scatter(id.xy, a, b, c);
    Scatter(id.xy, b, d, c);
}
