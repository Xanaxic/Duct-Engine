#include "ocean_macro_surface.hlsli"
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<uint> macroGrid : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState macroGridSampler : register(s0);

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> vertices : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState verticesSampler : register(s1);

float3 CachedVertex(uint2 p) {
    return vertices.Load(int3(p, 0)).xyz;
}

float Cross2(float2 a, float2 b) {
    return a.x * b.y - a.y * b.x;
}

bool ClipMacroEdge(float2 origin, float2 d, float2 a, float2 b, float side, inout float2 span) {
    const float2 edge = b - a;
    const float f = side * Cross2(edge, origin - a);
    const float df = side * Cross2(edge, d);
    if (abs(df) <= 1e-8)
        return f >= 0.0;
    if (df > 0.0)
        span.x = max(span.x, -f / df);
    else
        span.y = min(span.y, -f / df);
    return span.x <= span.y;
}

float ConfirmTriangle(float3 origin, float2 d, float2 span, float3 a, float3 b, float3 c) {
    const float det = Cross2(b.xz - a.xz, c.xz - a.xz);
    if (abs(det) <= 1e-8) return 0.0; // no positive-area footprint to confirm
    const float side = sign(det);
    if (!ClipMacroEdge(origin.xz, d, a.xz, b.xz, side, span) ||
        !ClipMacroEdge(origin.xz, d, b.xz, c.xz, side, span) ||
        !ClipMacroEdge(origin.xz, d, c.xz, a.xz, side, span)) return 0.0;
    float2 p = origin.xz - a.xz;
    const float y0 = a.y + (Cross2(p, c.xz - a.xz) * (b.y - a.y)
                     + Cross2(b.xz - a.xz, p) * (c.y - a.y)) / det;
    const float dy = (Cross2(d, c.xz - a.xz) * (b.y - a.y)
                    + Cross2(b.xz - a.xz, d) * (c.y - a.y)) / det;
    // Height over range along the triangle varies as a + b/s; an endpoint wins.
    return max((y0 - origin.y) / span.x, (y0 - origin.y) / span.y) + dy;
}

float2 TraceMacroHorizonSlope(float3 origin, float2 d, MacroSurface surface, float reach) {
    const float2 start = (origin.xz - surface.anchor.xy) / kMacroCell;
    const float2 limit = float2(d.x > 0.0 ? kMacroTiles : 0, d.y > 0.0 ? kMacroTiles : 0);
    const float2 inverse = float2(abs(d.x) > 1e-6 ? kMacroCell / d.x : 0.0,
                                 abs(d.y) > 1e-6 ? kMacroCell / d.y : 0.0);
    const float2 exit = (limit - start) * inverse;
    const float last = min(reach, min(inverse.x != 0.0 ? exit.x : reach,
                                      inverse.y != 0.0 ? exit.y : reach));
    const float epsilon = 0.0001 * kMacroCell;
    float s = epsilon;
    float lo = 0.0, hi = 0.0;
    uint level = 6;
    int work = 0;
    // Each iteration either descends or crosses the current cell's far edge.
    // A leaf with too many candidate triangles stays uncertain, never opaque.
    for (; work < 36 && s < last; ++work) {
        const float width = float(1u << level);
        const float2 at = start + min(s + epsilon, last) * d / kMacroCell;
        const int2 cell = clamp(int2(floor(at / width)), 0, int(kMacroTiles >> level) - 1);
        const float2 boundary = (float2(cell) + step(0.0, d)) * width;
        const float2 distance = (boundary - start) * inverse;
        const float end = min(last, min(inverse.x != 0.0 ? distance.x : last,
                                        inverse.y != 0.0 ? distance.y : last));
        const uint packed = macroGrid.Load(int4(cell, 0, level));
        const float bound = packed != 0u ? (DecodeHeight(packed) - origin.y) / s : 0.0;
        if (bound > lo && level > 0) {
            --level;
            continue;
        }
        if (bound > lo && end > s) {
            const uint2 low = uint2(macroGrid.Load(int4(cell, 1, 0)),
                                    macroGrid.Load(int4(cell, 2, 0)));
            const uint2 high = uint2(macroGrid.Load(int4(cell, 3, 0)),
                                     macroGrid.Load(int4(cell, 4, 0)));
            const uint2 extent = high - low + 1u;
            if (extent.x * extent.y <= 16u) {
                for (uint y = low.y; y <= high.y; ++y) {
                    for (uint x = low.x; x <= high.x; ++x) {
                        const uint2 q = uint2(x, y);
                        const float3 a = CachedVertex(q);
                        const float3 b = CachedVertex(q + uint2(1, 0));
                        const float3 c = CachedVertex(q + uint2(0, 1));
                        const float3 e = CachedVertex(q + 1u);
                        lo = max(lo, max(ConfirmTriangle(origin, d, float2(s, end), a, b, c),
                                         ConfirmTriangle(origin, d, float2(s, end), b, e, c)));
                    }
                }
            } else {
                hi = max(hi, bound);
            }
        }
        s = max(end, s + epsilon);
        level = min(6u, level + 1u);
    }
    if (s < last) {
        const uint top = macroGrid.Load(int4(0, 0, 0, 8));
        if (top != 0u) hi = max(hi, (DecodeHeight(top) - origin.y) / s);
    }
    return float2(lo, max(lo, hi));
}

float3 TraceOrigin(uint2 cell, uint cellsPerTexel) {
    // Each visibility texel samples the displaced rest mesh at its centre.
    const uint2 q = cell * cellsPerTexel + kMacroTiles / 2 + cellsPerTexel / 2;
    const float3 b = CachedVertex(q + uint2(1, 0));
    const float3 c = CachedVertex(q + uint2(0, 1));
    const float3 a = CachedVertex(q);
    const float3 geometric = cross(c - a, b - a);
    const float slope = length(geometric.xz) * rsqrt(max(dot(geometric, geometric), 1e-12));
    const float bias = kMacroCell * (0.006 + 0.035 * slope) + 0.75 * 0.03;
    const float3 receiver = cellsPerTexel == 1 ? 0.5 * (b + c) : a;
    return receiver + float3(0.0, bias, 0.0);
}

bool TraceActive(float3 origin, MacroSurface surface) {
    const float2 delta = origin.xz - surface.wave.xz;
    const float2 grid = (origin.xz - surface.anchor.xy) / (kMacroTiles * kMacroCell);
    return dot(delta, delta) <= 360.0 * 360.0 && all(grid >= 0.0) && all(grid < 1.0);
}

float SolarDiskVisibility(float beta, float gamma) {
    const float z = clamp((beta - gamma) / 0.004625, -1.0, 1.0);
    return (acos(-z) + z * sqrt(max(0.0, 1.0 - z * z))) / kPi;
}
