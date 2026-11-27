#include "physical_sky_view.hlsli"

struct CubeParameters {
    uint4 copyLayout; // side, byte offset, row pitch, face pitch
    float4 sunDirectionRoughness;
    float4 irradiance;
};
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<CubeParameters> parameters;
#else
ConstantBuffer<CubeParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
RWStructuredBuffer<uint2> packedPixels : register(u1, space0);

float3 CubeRay(uint3 id) {
    const float2 uv = (float2(id.xy) + 0.5) * 2.0 / parameters.copyLayout.x - 1.0;
    return AtmosCubeDirection(id.z, uv.x, uv.y);
}

void StoreCubePixel(uint3 id, float3 color) {
    const uint4 layout = parameters.copyLayout;
    const uint address = layout.y + id.z * layout.w + id.y * layout.z + id.x * 8;
    const uint3 rgb = f32tof16(LimitSkyRadiance(color));
    packedPixels[address / 8] = uint2(rgb.x | (rgb.y << 16), rgb.z | (f32tof16(1.0) << 16));
}
