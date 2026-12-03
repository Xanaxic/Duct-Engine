#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#include "ocean_capillary_spectrum.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> spectrum : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState spectrumSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> slopeFrequency : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const float2 K = CapillaryWaveVector(id.xy, simulation.size);
    if (any(id.xy == 0u) || all(K == 0.0)) {
        slopeFrequency[id.xy] = 0.0;
        return;
    }
    const float lattice = kTau / 200.0;
    const float omegaQ = round(CapillaryDispersion(length(K)) / lattice) * lattice;
    float sn, cs;
    sincos(omegaQ * simulation.time, sn, cs);
    const float4 h0 = spectrum.Load(int3(id.xy, 0));
    const float2 h = ComplexProduct(h0.xy, float2(cs, sn)) + ComplexProduct(h0.zw, float2(cs, -sn));
    const float2 ih = float2(-h.y, h.x);
    // Combine the two Hermitian slope transforms as Sx + i*Sz.
    const float2 packed = K.x * ih + K.y * float2(-ih.y, ih.x);
    slopeFrequency[id.xy] = float4(packed, 0.0, 0.0);
}
