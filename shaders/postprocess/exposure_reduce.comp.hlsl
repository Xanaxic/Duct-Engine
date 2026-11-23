#include "exposure_buffer.inc"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint> exposureData : register(u0, space0);

struct Parameters {
    float minEV, maxEV, compensationEV, dt, speedUp, speedDown;
    uint lowBP, highBP;
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

static const uint kBasis = 10000u;
groupshared uint prefix[kBins];
groupshared float2 sums[kBins];

// The whole-number part can exceed float's integer precision; subtract before converting.
uint2 Boundary(uint total, uint basisPoints) {
    const uint r = (total % kBasis) * basisPoints;
    return uint2((total / kBasis) * basisPoints + r / kBasis, r % kBasis);
}

bool Less(uint2 a, uint2 b) {
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}

float Overlap(uint prefixWeight, uint weight, uint2 low, uint2 high) {
    const uint2 first = uint2(prefixWeight, 0u);
    const uint2 last = uint2(prefixWeight + weight, 0u);
    const uint2 a = Less(first, low) ? low : first;
    const uint2 b = Less(high, last) ? high : last;
    if (!Less(a, b)) return 0.0;
    const uint borrow = b.y < a.y ? 1u : 0u;
    return float(b.x - a.x - borrow) + float(b.y + borrow * kBasis - a.y) * 0.0001;
}

[numthreads(256, 1, 1)]
void main(uint i : SV_GroupIndex) {
    const uint weight = exposureData[i];
    prefix[i] = weight;
    GroupMemoryBarrierWithGroupSync();
    for (uint step = 1u; step < kBins; step <<= 1u) {
        const uint add = i >= step ? prefix[i - step] : 0u;
        GroupMemoryBarrierWithGroupSync();
        prefix[i] += add;
        GroupMemoryBarrierWithGroupSync();
    }
    const uint total = prefix[kBins - 1u];
    const uint before = prefix[i] - weight;
    const float k = Overlap(before, weight, Boundary(total, parameters.lowBP),
                            Boundary(total, parameters.highBP));
    float mu = 0.0;
    if (k > 0.0 && weight != 0u) {
        const float rawMu = kMinLogLum + kBinWidth *
            (float(i) + (float(exposureData[kMoment + i]) / float(weight)) / 63.0);
        mu = clamp(rawMu, log2(asfloat(exposureData[kLow + i])),
                          log2(asfloat(exposureData[kHigh + i])));
    }
    sums[i] = float2(k * mu, k);
    GroupMemoryBarrierWithGroupSync();
    for (uint step = kBins / 2u; step > 0u; step >>= 1u) {
        if (i < step) sums[i] += sums[i + step];
        GroupMemoryBarrierWithGroupSync();
    }
    if (i == 0u) {
        const float dt = IsFiniteBits(parameters.dt) ? clamp(parameters.dt, 0.0, 0.1) : 0.0;
        const float prevEV = asfloat(exposureData[kAdaptedEV]);
        uint valid = exposureData[kValidHistory] != 0u && IsFiniteBits(prevEV) ? 1u : 0u;
        const float prev = clamp(valid != 0u ? prevEV : 0.0, parameters.minEV, parameters.maxEV);
        float adapted = prev;
        const float2 reduced = sums[0];
        const float mean = reduced.y > 0.0 ? reduced.x / reduced.y : 0.0;
        if (total > 0u && reduced.y > 0.0 && IsFiniteBits(mean)) {
            const float target = clamp(mean - log2(0.18), parameters.minEV, parameters.maxEV);
            const float speed = target > prev ? parameters.speedUp : parameters.speedDown;
            adapted = valid == 0u ? target : target + (prev - target) * exp2(-speed * dt);
            valid = 1u;
        }
        exposureData[kAdaptedEV] = asuint(adapted);
        exposureData[kCurrentExposure] = asuint(exp2(parameters.compensationEV - adapted));
        exposureData[kValidHistory] = valid;
    }
}
