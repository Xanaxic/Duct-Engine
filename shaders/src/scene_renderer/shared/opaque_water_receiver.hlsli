// The water pass reads point-sampled pre-atmosphere opaque RGB. Its spare half-float alpha holds
// the bit pattern of one positive normal half: 2048 diffuse codes at each of 15 levels of the sun
// visibility already applied to this pixel, which write and load back exactly. Masked fragments
// have already passed coverage testing. Transparent and non-water views keep alpha.
static const uint kWaterReceiverFirstHalf = 0x0400u;
static const uint kWaterReceiverVisibilityLevels = 14u;

float PackWaterReceiver(float3 response, float sunVisibility) {
    uint3 q = uint3(round(sqrt(saturate(response)) * float3(15, 15, 7)));
    uint v = uint(round(saturate(sunVisibility) * kWaterReceiverVisibilityLevels));
    return f16tof32(kWaterReceiverFirstHalf + ((v << 11) | q.x | (q.y << 4) | (q.z << 8)));
}

// Dither a visibility onto the packed levels; noise is uniform in [0, 1). A pixel that applies
// the result itself lets water remove exactly the sun it added.
float WaterReceiverVisibility(float visibility, float noise) {
    return floor(saturate(visibility) * kWaterReceiverVisibilityLevels + noise) /
           kWaterReceiverVisibilityLevels;
}

struct WaterReceiver {
    float3 diffuse;
    float sunVisibility;
};
WaterReceiver UnpackWaterReceiver(float packed) {
    uint bits = max(f32tof16(packed), kWaterReceiverFirstHalf) - kWaterReceiverFirstHalf;
    float3 q = float3(bits & 15, (bits >> 4) & 15, (bits >> 8) & 7) / float3(15, 15, 7);
    WaterReceiver receiver;
    receiver.diffuse = q * q;
    receiver.sunVisibility = min(float(bits >> 11) / kWaterReceiverVisibilityLevels, 1.0);
    return receiver;
}
