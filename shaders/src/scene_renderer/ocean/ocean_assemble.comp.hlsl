// Translate ocean_fft_plan_assemble.comp: decode paired fields and signed curvature.
#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> spaceFields : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState spaceFieldsSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2DArray<float4> oceanDisplacement : register(u1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rg16f")]]
#endif
RWTexture2DArray<float2> oceanSlope : register(u2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2DArray<float4> oceanFoamDerivatives : register(u3, space0);

float4 Field(int2 p, uint slice) {
    const int2 q = p & int(simulation.size - 1);
    const float checker = ((q.x + q.y) & 1) == 0 ? 1.0 : -1.0;
    return spaceFields.Load(int4(q, slice, 0)) * checker;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 p = id.xy;
    const uint slopeSlice = id.z * 2 + 1;
    const float4 f0 = Field(p, slopeSlice - 1);
    const float4 f1 = Field(p, slopeSlice);
    const float lambda = CascadeChoppiness(id.z, simulation.choppiness);
    const float2 xp = Field(p + int2(1, 0), slopeSlice).rg;
    const float2 xm = Field(p - int2(1, 0), slopeSlice).rg;
    const float2 zp = Field(p + int2(0, 1), slopeSlice).rg;
    const float2 zm = Field(p - int2(0, 1), slopeSlice).rg;
    const float laplacian = ((xp.x - xm.x) + (zp.y - zm.y)) *
                           (0.5 * float(simulation.size) / kLengths[id.z]);
    oceanFoamDerivatives[id] = float4(f1.ba, f0.a, laplacian);
    oceanDisplacement[id] = float4(lambda * f0.r, f0.b, lambda * f0.g, 0);
    // Rest-space height gradient, before applying the horizontal displacement Jacobian.
    oceanSlope[id] = f1.rg;
}
