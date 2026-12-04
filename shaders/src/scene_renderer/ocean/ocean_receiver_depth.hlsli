// Reconstruct from this view's actual jittered logical projection.
uint2 ReceiverExtent() {
    uint w, h;
    opaqueDepth.GetDimensions(w, h);
    return uint2(w, h);
}
float3 ReceiverWorld(float2 uv, float depth) {
    float4 p = mul(ocean.inverseVp, float4(2 * uv - 1, depth, 1));
    return p.xyz / p.w;
}
static const float kClearReceiverDepth = 1.0 - 1e-6;
struct ReceiverHit {
    float3 p;
    float2 uv;
    float pixel;
};

bool ReadReceiver(float2 uv, out ReceiverHit hit) {
    hit = (ReceiverHit)0;
    if (any(uv < 0) || any(uv >= 1))
        return false;
    uint2 extent = ReceiverExtent();
    uint2 xy = uint2(uv * extent);
    float depth = opaqueDepth.Load(int3(xy, 0));
    if (depth >= kClearReceiverDepth)
        return false;
    hit.uv = (xy + 0.5) / extent;
    hit.p = ReceiverWorld(hit.uv, depth);
    hit.pixel = max(1e-5, length(ReceiverWorld(hit.uv + 1.0 / extent, depth) - hit.p));
    return true;
}

struct RefractionFootprint {
    int2 lo;
    float4 depths, weights;
    float pointDepth;
};

bool RefractedDepth(float2 uv, float waterZ, out RefractionFootprint taps) {
    taps = (RefractionFootprint)0;
    int2 size = int2(ReceiverExtent());
    float2 texel = uv * size - 0.5;
    taps.lo = int2(floor(texel));
    if (any(taps.lo < 0) || any(taps.lo + 1 >= size))
        return false;
    taps.depths = float4(opaqueDepth.Load(int3(taps.lo, 0)),
                         opaqueDepth.Load(int3(taps.lo + int2(1, 0), 0)),
                         opaqueDepth.Load(int3(taps.lo + int2(0, 1), 0)),
                         opaqueDepth.Load(int3(taps.lo + 1, 0)));
    if (min(min(taps.depths.x, taps.depths.y), min(taps.depths.z, taps.depths.w)) <= waterZ + 1e-5)
        return false;
    float2 f = frac(texel);
    taps.weights = float4((1-f.x) * (1-f.y), f.x * (1-f.y), (1-f.x) * f.y, f.x * f.y);
    taps.pointDepth = taps.depths[(f.x >= 0.5 ? 1 : 0) + (f.y >= 0.5 ? 2 : 0)];
    return true;
}

// Choose a same-surface difference rather than spanning a silhouette.
bool ReceiverAxis(ReceiverHit h, float2 du, out float3 d) {
    ReceiverHit a, b;
    bool left = ReadReceiver(h.uv - du, a), right = ReadReceiver(h.uv + du, b);
    float3 da = h.p - a.p, db = b.p - h.p;
    d = left && (!right || dot(da, da) < dot(db, db)) ? da : db;
    return (left || right) && length(d) < 32 * h.pixel;
}
