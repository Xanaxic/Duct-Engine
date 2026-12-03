// Transport active and residual densities and the residual age moment.
#include "ocean_common.hlsli"
struct FoamConstants { float4 origins[4]; float4 rates, step; };
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<FoamConstants> foam : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> foamSource : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState foamSourceSampler : register(s0, space0);
#ifndef DUCT_INITIAL_FOAM_HISTORY
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> history : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState historySampler : register(s1, space0);
#endif
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> solution : register(u2, space0);
float4 PreviousState(int2 p, uint cascade) {
#ifdef DUCT_INITIAL_FOAM_HISTORY
    return float4(0, 1, 0, 0);
#else
    // Integer recentering retains exact history texels. Never wrap a long
    // swell's foam at the fine grid's boundary.
    p = clamp(p, 0, ((int2)((uint(foam.rates.x)) - 1)));
    const float cellsPerMetre = float((uint(foam.rates.x))) / kFoamLengths[cascade];
    const float2 displacement = foam.origins[cascade].xy - foam.origins[cascade].zw;
    int2 q = p + int2(round(displacement * cellsPerMetre));
    if (all(q >= 0) && all(q < int((uint(foam.rates.x)))))
        return history.Load(int4(q, cascade, 0));
    float2 world = foam.origins[cascade].xy + (float2(p) + 0.5) * kFoamLengths[cascade] / float((uint(foam.rates.x)));
    for (int level = int(cascade) - 1; level >= 0; --level) {
        float2 uv = (world - foam.origins[level].zw) / kFoamLengths[level];
        if (any(uv < 0.0) || any(uv >= 1.0)) continue;
        float2 pixel = uv * float((uint(foam.rates.x))) - 0.5;
        int2 base = int2(floor(pixel));
        float2 f = frac(pixel);
        int2 hi = ((int2)((uint(foam.rates.x)) - 1));
        return lerp(lerp(history.Load(int4(clamp(base, 0, hi), level, 0)),
                       history.Load(int4(clamp(base + int2(1, 0), 0, hi), level, 0)), f.x),
                   lerp(history.Load(int4(clamp(base + int2(0, 1), 0, hi), level, 0)),
                       history.Load(int4(clamp(base + int2(1, 1), 0, hi), level, 0)), f.x), f.y);
    }
    return float4(0, 1, 0, 0);
#endif
}

float2 ResidualMass(int2 p, uint cascade) {
    float4 state = PreviousState(p, cascade);
    return state.ab * state.g;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    int2 p = id.xy;
    float4 sourceArea = foamSource.Load(int4(id, 0));
    float4 state = PreviousState(p, id.z);
    float area = max(sourceArea.g, 0.05);
    float activeMass = state.r * state.g;
    float2 oldMass = state.ab * state.g;
    // Clamped neighbours give zero diffusive boundary flux. The visible
    // border blends into the enclosing, coarser grid.
    const float spacing = kFoamLengths[id.z] / float((uint(foam.rates.x)));
    oldMass += foam.step.x / (spacing * spacing) * (ResidualMass(p + int2(1, 0), id.z)
        + ResidualMass(p - int2(1, 0), id.z) + ResidualMass(p + int2(0, 1), id.z)
        + ResidualMass(p - int2(0, 1), id.z) - 4.0 * oldMass);
    float a0 = activeMass / area;
    float2 residualState = max(oldMass, 0.0) / area;
    float r0 = residualState.x;
    float lifetime = max(sourceArea.b, 0.1);
    float k = max((foam.rates.z) / lifetime, 1e-4), d = max((foam.rates.w) / lifetime, 1e-4);
    float ea = exp(-k * (foam.rates.y)), er = exp(-d * (foam.rates.y));
    float equilibrium = sourceArea.r / k;
    float a1 = a0 * ea + equilibrium * (1.0 - ea);
    // Exact coupled birth/aging solution for a constant source this frame.
    // The equal-rate limit avoids cancellation when the controls coincide.
    float coupled = abs(k - d) < 1e-3 ? (foam.rates.y) * er : (er - ea) / (k - d);
    float r1 = r0 * er + (foam.step.y / lifetime) * (equilibrium * (1.0 - er) / d
        + (a0 - equilibrium) * coupled);
    a1 = max(a1, 0.0);
    r1 = max(r1, 0.0);
    // Transport/diffuse the age moment with the same mass, then integrate
    // M' = R - d*M. New deposits enter with age zero. The trapezoidal source
    // integral is second order; source-free aging is exact.
    float ageMoment = residualState.y * er + 0.5 * (foam.rates.y) * (r0 * er + r1);
    solution[id] = float4(a1, area, ageMoment, r1);
}
