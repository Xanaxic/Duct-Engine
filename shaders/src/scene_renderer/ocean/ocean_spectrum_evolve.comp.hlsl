// The reference uses loop-quantized finite-depth dispersion.
#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> spectrum : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState spectrumSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> animated : register(u1, space0);
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    float2 h = 0.0;
    if (length(WaveVector(id.xy,id.z,simulation.size)) > 1e-6) {   // plan section 5: zero frequency must stay zero
        const float4 h0 = spectrum.Load(int4(id, 0));
        const float2 h0Fwd   = h0.rg;   // H0(k)
        const float2 h0Mirror = h0.ba;  // conj(H0(-k))

        const float omega = Dispersion(length(WaveVector(id.xy, id.z, simulation.size)), simulation.depth);

        // Quantized angular frequency for the exact loop (plan section 14):
        //   omega0 = 2*PI / T_repeat,  omega_q = round(omega / omega0) * omega0
        const float omega0 = kTau / simulation.repeatTime;
        const float omegaQ = round(omega / omega0) * omega0;

        const float phi = omegaQ * simulation.time;
        const float c = cos(phi);
        const float s = sin(phi);

        // H0 * e^{+i*phi}: (a+bi)(c+si) = (a*c - b*s) + (a*s + b*c)i
        // conj(H0(-k)) * e^{-i*phi}: (m+ni)(c-si) = (m*c + n*s) + (n*c - m*s)i
        h.x = (h0Fwd.x * c - h0Fwd.y * s) + (h0Mirror.x * c + h0Mirror.y * s);
        h.y = (h0Fwd.x * s + h0Fwd.y * c) + (h0Mirror.y * c - h0Mirror.x * s);
    }

    animated[id] = float4(h, 0, 0);
}
