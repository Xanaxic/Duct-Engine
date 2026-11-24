#ifndef DUCT_SHADOW_ROTATION_INC
#define DUCT_SHADOW_ROTATION_INC

uint ShadowNoiseBits(uint state) {
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float ViewportShadowRotation(float2 pixel, uint temporalPhase) {
    // Full-coordinate Q0.32 IGN + PCG. Zero retains the static spatial phase.
    uint2 id = uint2(max(pixel, float2(0.0, 0.0)));
    uint phase = id.x * 288237660u + id.y * 25070368u;
    uint bits = ShadowNoiseBits((id.x ^ (id.y << 16u)) * 747796405u + 2891336453u);
    float angle = float(phase >> 8u) * (52.9829189 / 16777216.0) +
                  0.75 * float(bits & 0xffffu) / 65536.0;
    if (temporalPhase != 0u)
        angle += DUCT_SHADOW_FRAC(float(temporalPhase) * 0.61803398874989485);
    return 6.28318530718 * DUCT_SHADOW_FRAC(angle);
}

#endif
