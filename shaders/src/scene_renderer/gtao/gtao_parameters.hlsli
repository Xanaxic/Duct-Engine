struct GtaoParameters {
    uint4 extent;
    float4 depthRadiusIntensity;
    float4 inverseProjectionXY;
    uint4 projection;
};

static const float kGtaoFalloff = 0.615;

int2 ClampGtaoPixel(int2 pixel, uint2 extent) {
    return clamp(pixel, int2(0, 0), int2(extent) - 1);
}

float QuantizeGtaoUNorm(float x) {
    return floor(255.0 * saturate(x) + 0.5) / 255.0;
}
