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
uint hash(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float rand01(uint seed) {
    return float(hash(seed)) / 4294967295.0;
}

// Box-Muller: standard normal N(0,1).
float gaussian(uint seed) {
    const float u = max(rand01(seed), 1e-7);
    const float v = rand01(seed * 0x9E3779B1u + 0x12345u);
    return sqrt(-2.0 * log(u)) * cos(2.0 * kPi * v);
}

// --- Finite-depth dispersion relation (plan section 7) ---------------------
float dispersion(float kMag) {
    return sqrt(kGravity * kMag * tanh(min(kMag * simulation.depth, 20.0)));
}

float dispersionDerivative(float kMag) {
    const float th = tanh(min(kMag * simulation.depth, 20.0));
    const float ch = cosh(min(kMag * simulation.depth, 20.0));
    const float omega = dispersion(kMag);
    // dω/dk = g [ T + kh(1-T²) ] / (2ω)
    return kGravity * (th + kMag * simulation.depth * (1.0 - th * th)) / (2.0 * omega);
}

// --- JONSWAP parameters (plan section 8) -----------------------------------
float jonswapAlpha(float fetch, float windSpeed) {
    return 0.076 * pow(kGravity * fetch / (windSpeed * windSpeed), -0.22);
}

float jonswapPeakOmega(float fetch, float windSpeed) {
    return 22.0 * pow(windSpeed * fetch / (kGravity * kGravity), -0.33);
}

// --- TMA shallow-water correction (plan section 9) --------------------------
float tmaCorrection(float omega) {
    const float omegaH = omega * sqrt(simulation.depth / kGravity);
    if (omegaH <= 1.0) {
        return 0.5 * omegaH * omegaH;
    }
    if (omegaH < 2.0) {
        return 1.0 - 0.5 * (2.0 - omegaH) * (2.0 - omegaH);
    }
    return 1.0;
}

float wrapPi(float a) {
    // Map a into [-kPi, kPi].
    return a - 2.0 * kPi * floor((a + kPi) / (2.0 * kPi));
}

// --- Directional spreading (plan section 10) --------------------------------
// Normalization of the Cosine-2s kernel (polynomial fit, plan 10.3).
float normalizationFactor(float s) {
    const float s2 = s * s;
    const float s3 = s2 * s;
    const float s4 = s3 * s;
    if (s < 5.0) {
        return -0.000564 * s4 + 0.00776 * s3 - 0.044 * s2 + 0.192 * s + 0.163;
    }
    return -4.80e-08 * s4 + 1.07e-05 * s3 - 9.53e-04 * s2 + 5.90e-02 * s + 3.93e-01;
}

float cosine2s(float theta, float s) {
    return normalizationFactor(s) * pow(max(abs(cos(0.5 * theta)), 1e-6), 2.0 * s);
}

// Frequency-dependent spreading exponent (plan 10.2).
float spreadPower(float omega, float peakOmega) {
    if (omega > peakOmega) {
        return 9.77 * pow(abs(omega / peakOmega), -2.5);
    }
    return 6.97 * pow(abs(omega / peakOmega), 5.0);
}

float directionSpectrum(float theta, float omega, float peakOmega, float uSwell, float uWindAngle, float uSpreadBlend) {
    const float s = spreadPower(omega, peakOmega)
                  + 16.0 * tanh(min(omega / peakOmega, 20.0)) * uSwell * uSwell;
    // Broad isotropic-ish: (2/π) cos²(Δθ); focused: Cosine-2s around wind dir.
    const float delta = wrapPi(theta - uWindAngle);
    return lerp(2.0 / kPi * cos(delta) * cos(delta),
               cosine2s(delta, s),
               uSpreadBlend);
}

// --- Short-wave fade (plan section 11) --------------------------------------
float shortWavesFade(float kLength) {
    const float uShortWaveFade = simulation.shortWaveFade;
    return exp(-uShortWaveFade * uShortWaveFade * kLength * kLength);
}

// --- Complementary raised-cosine cascade band weight (plan section 4) -------
// Adjacent cascades SHARE one overlap window at each boundary
// (kMax_c == kMin_{c+1}): the window is [kEdge*(1-0.1), kEdge], the lower
// cascade uses f(t) and the upper uses f(1-t) (raised cosine satisfies
// f(t) + f(1-t) = 1), so w_c + w_{c+1} = 1 and sum over cascades ~ 1 at
// every k (plan: "sum w_c(k) ~= 1"). The low-side support extends 10%
// BELOW kMin so it matches the previous cascade's high-side window exactly;
// the old per-cascade 10%-of-bandwidth ramps were independent and peaked
// sum(w) at 2.0.
float cascadeBandWeight(float kLength, float kMin, float kMax) {
    const float hLow  = 0.1 * kMin;   // shared with cascade c-1's high edge
    const float hHigh = 0.1 * kMax;   // shared with cascade c+1's low edge
    if (kLength < kMin - hLow || kLength > kMax) {
        return 0.0;
    }
    float w = 0.0;
    if (kLength >= kMin - hLow && kLength < kMin) {
        const float t = (kLength - (kMin - hLow)) / max(hLow, 1e-6);
        w = 0.5 - 0.5 * cos(kPi * t);
    } else if (kLength <= kMax - hHigh) {
        w = 1.0;
    } else if (kLength <= kMax) {
        const float t = (kLength - (kMax - hHigh)) / max(hHigh, 1e-6);
        w = 0.5 - 0.5 * cos(kPi * (1.0 - t));
    }
    return w;
}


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
