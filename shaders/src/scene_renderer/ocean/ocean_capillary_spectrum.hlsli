static const float kCapillaryLength = 4.0;
static const float kCapillaryTransition = 4.0 * kPi;
static const float kCapillaryWaveNumber = sqrt(1025.0 * kGravity / 0.074);

float CapillaryDispersion(float k) {
    const float ratio = k / kCapillaryWaveNumber;
    return sqrt(kGravity * k * (1.0 + ratio * ratio));
}

float2 CapillaryWaveVector(uint2 texel, uint resolution) {
    return (float2(texel) - 0.5 * resolution) * (kTau / kCapillaryLength);
}
