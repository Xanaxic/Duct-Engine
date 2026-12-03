// Translate ocean_fft_plan_packdisplace.comp: two real fields per complex transform.
#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> animated : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState animatedSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> frequency : register(u1, space0);
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const float2 K = WaveVector(id.xy, id.z, simulation.size);
    const float kLength = length(K);
    const float2 H = animated.Load(int4(id, 0)).rg;
    float2 Dx  = 0.0, Dz = 0.0, Dy = H;
    float2 Sx  = 0.0, Sz = 0.0;
    float2 Dxx = 0.0, Dzz = 0.0, Dxz = 0.0;
    if (kLength > 1e-6) {
        const float invK = 1.0 / kLength;
        const float kx = K.x;
        const float kz = K.y;
        const float cx = kx * invK;
        const float cz = kz * invK;

        // Horizontal displacement (plan section 15, Gerstner phase):
        //   X = +i*(kx/k)*H  ->  (-hi*cx, +hr*cx)   (crest compression)
        Dx = float2(-H.y * cx,  H.x * cx);
        Dz = float2(-H.y * cz,  H.x * cz);

        // Slopes (plan section 16).
        Sx = float2(-H.y * kx, H.x * kx);
        Sz = float2(-H.y * kz, H.x * kz);

        // Displacement derivatives (plan section 16).
        Dxx = float2(-H.x * kx * cx, -H.y * kx * cx);
        Dzz = float2(-H.x * kz * cz, -H.y * kz * cz);
        Dxz = float2(-H.x * kx * cz, -H.y * kx * cz);
    }

    // Two-real-signals packing (plan section 17).
    const float2 rg0 = float2(Dx.x - Dz.y, Dx.y + Dz.x);    // packReal(Dx, Dz)
    const float2 ba0 = float2(Dy.x - Dxz.y, Dy.y + Dxz.x);  // packReal(Dy, Dxz)
    const float2 rg1 = float2(Sx.x - Sz.y, Sx.y + Sz.x);    // packReal(Sx, Sz)
    const float2 ba1 = float2(Dxx.x - Dzz.y, Dxx.y + Dzz.x); // packReal(Dxx, Dzz)

    frequency[uint3(id.xy, id.z * 2)] = float4(rg0, ba0);
    frequency[uint3(id.xy, id.z * 2 + 1)] = float4(rg1, ba1);
}
