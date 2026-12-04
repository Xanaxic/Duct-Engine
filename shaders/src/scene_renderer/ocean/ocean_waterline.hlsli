struct WaterlineSample {
    float2 uv;
    float3 position, opaqueHdr;
    float distance;
    bool solid;
};

float4 SolidRefractionWeights(RefractionFootprint taps) {
    float4 w = taps.weights * float4(taps.depths < kClearReceiverDepth);
    return w / dot(w, 1.0);
}

float3 RefractedOpaqueColor(float2 uv, RefractionFootprint taps, float4 w) {
    if (all(taps.depths < kClearReceiverDepth))
        return opaqueColor.SampleLevel(opaqueColorSampler, uv, 0).rgb;
    // Only submerged geometry contributes to the bilinear contour band.
    float3 rgb = 0;
    [unroll] for (uint i = 0; i < 4; ++i)
        if (w[i] > 0)
            rgb += w[i] * opaqueColor.Load(int3(taps.lo + int2(i & 1u, i >> 1u), 0)).rgb;
    return rgb;
}

WaterlineSample RefractedReceiver(float2 uv, float waterZ, float3 world, float3 geometricNormal,
                                 float distanceToEye) {
    WaterlineSample r = (WaterlineSample)0;
    r.uv = uv;
    ReceiverHit original;
    const bool originalSolid = ReadReceiver(uv, original);
    const float origDist = originalSolid ? length(original.p - world) : 1e5;

    float shallowFade = smoothstep(0.0, 0.25, origDist);
    float3 perturbation = mul((float3x3)ocean.view, geometricNormal - float3(0, 1, 0));
    float2 extent = ReceiverExtent();
    float2 offset = perturbation.xy * (extent.y / extent) *
                    (0.055 * shallowFade / (1.0 + distanceToEye / 40.0));
    offset *= min(1.0, 0.015 / max(length(offset), 1e-6));
    float2 candidate = uv + ocean.interaction.x * offset;
    float edge = min(min(candidate.x, candidate.y), min(1 - candidate.x, 1 - candidate.y));
    offset *= ocean.interaction.x * smoothstep(1.0, 6.0, edge * min(extent.x, extent.y));
    if (any(offset != 0.0)) {
        RefractionFootprint taps;
        bool accepted = false;
        [unroll] for (uint i = 0; i < 3; ++i) {
            candidate = uv + offset;
            if (RefractedDepth(candidate, waterZ, taps)) {
                accepted = true;
                break;
            }
            offset *= 0.5;
        }
        if (accepted && taps.pointDepth < kClearReceiverDepth) {
            float4 w = SolidRefractionWeights(taps);
            float candDist = length(ReceiverWorld(candidate, dot(w, taps.depths)) - world);
            if (candDist < 0.25) {
                candidate = uv + offset * smoothstep(0.0, 0.25, candDist);
                accepted = RefractedDepth(candidate, waterZ, taps);
            }
        }
        if (accepted) {
            r.uv = candidate;
            // A clear refracted ray sees deep water, not the undisplaced object.
            if (taps.pointDepth >= kClearReceiverDepth)
                return r;
            float4 w = SolidRefractionWeights(taps);
            r.solid = true;
            r.position = ReceiverWorld(candidate, dot(w, taps.depths));
            r.distance = length(r.position - world);
            r.opaqueHdr = RefractedOpaqueColor(candidate, taps, w);
            return r;
        }
    }
    if (originalSolid) {
        r.solid = true;
        r.position = original.p;
        r.distance = origDist;
        r.opaqueHdr = opaqueColor.SampleLevel(opaqueColorSampler, original.uv, 0).rgb;
    }
    return r;
}
