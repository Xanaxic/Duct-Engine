
#ifndef DUCT_CSM_FILTER_INC
#define DUCT_CSM_FILTER_INC

struct CsmDepthFootprint {
    float4 depth;
    float4 weight;
    float4 planeDepth;
};

CsmDepthFootprint CsmGatherFootprint(int cascade, float2 tap, float2 receiver,
                                     float depth, float2 dzPerTexel) {
    tap = clamp(tap, float2(0.5, 0.5), DUCT_CSM_PARAMS.zz - 0.5);
    const float2 fraction = DUCT_SHADOW_FRAC(tap - 0.5);
    // Fetch the selected footprint well inside its hardware subtexel rounding interval.
    // The tap itself remains continuous: both PCF and blocker search use fraction.
    const float2 base = tap - fraction;
    const float z00 = depth + dot(dzPerTexel, base - receiver);
    CsmDepthFootprint footprint;
    // Both APIs order the gather BL, BR, TR, TL in logical texture coordinates (Y down).
    footprint.depth = DUCT_CSM_GATHER(cascade, (base + 0.5) * DUCT_CSM_PARAMS.y);
    footprint.planeDepth = z00 + float4(dzPerTexel.y, dzPerTexel.x + dzPerTexel.y,
                                         dzPerTexel.x, 0.0);
    footprint.weight = float4((1.0 - fraction.x) * fraction.y, fraction.x * fraction.y,
                              fraction.x * (1.0 - fraction.y),
                              (1.0 - fraction.x) * (1.0 - fraction.y));
    return footprint;
}

float4 CsmOccluded(CsmDepthFootprint footprint, float bias) {
    // Clear depth remains lit, including when the extrapolated plane reaches past far.
    return 1.0 - step(min(footprint.planeDepth - bias, 1.0), footprint.depth);
}

float CsmBilinearCompare(int cascade, float2 tap, float2 receiver, float depth,
                        float2 dzPerTexel, float bias) {
    const CsmDepthFootprint footprint = CsmGatherFootprint(cascade, tap, receiver, depth, dzPerTexel);
    return 1.0 - dot(footprint.weight, CsmOccluded(footprint, bias));
}

#endif
