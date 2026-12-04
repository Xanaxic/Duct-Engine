// The water pass reads point-sampled pre-atmosphere opaque RGB. Its spare
// half-float alpha can represent these 2048 codes exactly; masked fragments
// have already passed coverage testing. Transparent and non-water views keep alpha.
float PackWaterDiffuse(float3 response) {
    uint3 q = uint3(round(sqrt(saturate(response)) * float3(15, 15, 7)));
    return float(q.x | (q.y << 4) | (q.z << 8)) / 2048.0;
}
float3 UnpackWaterDiffuse(float packed) {
    uint bits = uint(round(packed * 2048.0));
    float3 q = float3(bits & 15, (bits >> 4) & 15, (bits >> 8) & 7) / float3(15, 15, 7);
    return q * q;
}
