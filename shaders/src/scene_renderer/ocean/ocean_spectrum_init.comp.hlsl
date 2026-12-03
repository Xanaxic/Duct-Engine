// Spectrum equations and calibration from OpenGL-Engine 28e730a, ocean_fft_plan_spectrum.comp.
#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> spectrum : register(u0, space0);
#include "ocean_spectrum_functions.hlsli"

float2 InitialSpectrum(uint2 texel, uint uCascade, bool swell) {
    const float4 angleOffsets = float4(-0.1396, 0.0873, -0.2618, 0.3491);
    const float4 energyWeights = float4(1.0, 0.9, 1.1, 1.4);
    const float uWindSpeed = swell ? 5.0 : simulation.windSpeed;
    const float uFetch = swell ? simulation.swellFetch : simulation.fetch;
    const float uWindAngle = angleOffsets[uCascade] + simulation.windDirection +
                             (swell ? simulation.swellDirection : 0.0);
    const float uSwell = swell ? 0.8 : 0.4;
    const float uSpreadBlend = swell ? 0.4 : simulation.spreadBlend;
    const float uGamma = swell ? simulation.swellGamma : 5.0;
    const float uScale = simulation.scale * energyWeights[uCascade] *
                         (swell ? simulation.swellIntensity : 1.0);
    const float uSeed = float(simulation.seed) + (swell ? 99991.0 : 0.0);
    const float halfN = float(simulation.size) * 0.5;
    const float deltaK = 2.0 * kPi / kLengths[uCascade];
    const float2 K = (float2(texel) - halfN) * deltaK;
    const float kLength = length(K);

    // kMin/kMax from this cascade's wavelength band (plan section 4).
    const float kMin = 2.0 * kPi / kMaxWavelength[uCascade];
    const float kMax = 2.0 * kPi / kMinWavelength[uCascade];

    float2 h0 = 0.0;
    // Guard matches the complementary weight's support: low side extends 10%
    // below kMin, high side ends at kMax (the weight is already 0 beyond).
    if (kLength >= kMin * 0.9 && kLength <= kMax && kLength > 1e-6) {
        const float kAngle = atan2(K.y, K.x);
        const float omega = dispersion(kLength);
        const float dOmegadk = dispersionDerivative(kLength);

        const float alpha = jonswapAlpha(uFetch, uWindSpeed);
        const float peakOmega = jonswapPeakOmega(uFetch, uWindSpeed);

        // JONSWAP + TMA (plan sections 8-9).
        const float sigma = (omega <= peakOmega) ? 0.07 : 0.09;
        const float r = exp(-(omega - peakOmega) * (omega - peakOmega)
                            / (2.0 * sigma * sigma * peakOmega * peakOmega));
        const float oneOverOmega = 1.0 / max(omega, 1e-6);
        const float peakOverOmega = peakOmega / omega;
        const float jonswap = alpha * kGravity * kGravity
                            * pow(oneOverOmega, 5.0)
                            * exp(-1.25 * pow(peakOverOmega, 4.0))
                            * pow(max(uGamma, 1e-4), r);

        // Angular-frequency spectrum -> wavenumber spectrum (plan section 12).
        // S(k) = S(omega) * |dω/dk| / k ;  E = S(k) * dk²
        const float s = jonswap * tmaCorrection(omega)
                      * directionSpectrum(kAngle, omega, peakOmega, uSwell, uWindAngle, uSpreadBlend)
                      * shortWavesFade(kLength)
                      * cascadeBandWeight(kLength, kMin, kMax);

        const float bandScale = s * abs(dOmegadk) / max(kLength, 1e-4)
                              * deltaK * deltaK;
        // Plan section 22 fixes the inverse-FFT normalization at 1/N^2
        // (verified by the Phase 4/5 acceptance tests). To keep spatial wave
        // heights physically correct — std ~ sqrt(sum_k E_k) — the spectral
        // coefficients must be the discrete Fourier coefficients of the
        // field, i.e. carry the N^2 factor:
        //   y(x) = sum_k H_k e^{ikx} / N^2,  H_k = N^2 * xi * sqrt(2 E_k)
        // Without it the heights shrink by 1/N^2 (~1e-6) and the surface is
        // invisible (measured 1e-4 with 376 non-zero modes of |H0|~10).
        const float amplitude = float(simulation.size) * float(simulation.size)
                              * uScale
                              * sqrt(2.0 * max(bandScale, 0.0));

        // Deterministic Gaussian random phase (plan section 6): the seed must
        // include pixel x, pixel y, cascade index, and the global seed so
        // that (a) the spectrum is stable across frames for a fixed seed, and
        // (b) different seeds and different cascades produce decorrelated
        // random amplitudes.
        const uint seed = uint(texel.x) * 2654435761u
                        + uint(texel.y) * 40503u
                        + uint(uCascade) * 0x9E3779B9u
                        + asuint(uSeed) * 0x7F4A7C15u;
        const float g1 = gaussian(seed);
        const float g2 = gaussian(seed + 0x9E3779B9u);
        h0 = float2(g1, g2) * amplitude;
    }

    return h0;
}

float2 BothSpectra(uint2 texel, uint cascade) {
    return InitialSpectrum(texel, cascade, false) + InitialSpectrum(texel, cascade, true);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 opposite = (simulation.size - id.xy) & (simulation.size - 1);
    spectrum[id] = float4(BothSpectra(id.xy,id.z), BothSpectra(opposite,id.z) * float2(1,-1));
}
