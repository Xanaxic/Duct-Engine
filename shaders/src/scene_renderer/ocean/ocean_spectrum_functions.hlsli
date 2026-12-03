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
