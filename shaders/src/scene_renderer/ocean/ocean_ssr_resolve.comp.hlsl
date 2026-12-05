#include "ocean_ssr_compute.hlsli"
#include "ocean_capillary_spectrum.hlsli"
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> waterGeom : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState waterGeomSampler : register(s4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> hit : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState hitSampler : register(s5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> opaqueColor : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState opaqueColorSampler : register(s6, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> colorPyramid : register(t7, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
SamplerState colorPyramidSampler : register(s7, space0);
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
Texture2D<float2> capillarySlope : register(t8, space0);
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
SamplerState capillarySlopeSampler : register(s8, space0);
#ifdef __spirv__
[[vk::binding(9, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> capillaryMoments : register(t9, space0);
#ifdef __spirv__
[[vk::binding(9, 0), vk::combinedImageSampler]]
#endif
SamplerState capillaryMomentsSampler : register(s9, space0);
#ifdef __spirv__
[[vk::binding(10, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> resolved : register(u10, space0);

float2 ProjectSlope(float3 P, float3 V, float2 slope, float distance) {
    float3 N=normalize(float3(-slope.x,1,-slope.y));
    float4 h=mul(ocean.vp,float4(P+reflect(-V,N)*distance,1));
    return (h.xy/max(h.w,1e-5)*0.5+0.5)*ocean.ssrExtent.xy;
}
float4 FilterHit(uint2 id,float4 g,float z,float4 H) {
    float2 size=ocean.ssrExtent.xy, uv=(id+0.5)/ocean.ssrExtent.zw;
    float3 P=SsrWorld(uv,z), V=SsrEye(uv), N=SsrOctDecode(g.xy);
    float2 slope=-N.xz/max(N.y,0.05);
    float footprint=length(SsrWorld(uv+float2(1/size.x,0),z)-P);
    uint w,h;
    capillarySlope.GetDimensions(w,h);
    float lodC=log2(max(1,footprint*w/kCapillaryLength));
    float2 cuv=P.xz/kCapillaryLength;
    float2 mu=capillarySlope.SampleLevel(capillarySlopeSampler,cuv,lodC);
    float3 moment=capillaryMoments.SampleLevel(capillaryMomentsSampler,cuv,lodC).xyz;
    float keep=(1-smoothstep(0.015,0.08,footprint))*(1-smoothstep(40,140,SsrViewDepth(z)));
    float3 cov=(moment-keep*keep*float3(mu.x*mu.x,mu.x*mu.y,mu.y*mu.y)+ocean.capillary.xyz)
               *pow(ocean.capillary.w*ocean.optics.y,2)+float3(g.z,0,g.w);
    cov.xz=max(cov.xz,0);
    cov.y=clamp(cov.y,-sqrt(cov.x*cov.z),sqrt(cov.x*cov.z));
    float2 e=float2(0.002,0);
    float2 jx=(ProjectSlope(P,V,slope+e,H.z)-ProjectSlope(P,V,slope-e,H.z))/(2*e.x);
    float2 jy=(ProjectSlope(P,V,slope+e.yx,H.z)-ProjectSlope(P,V,slope-e.yx,H.z))/(2*e.x);
    float2x2 J=float2x2(jx.x,jy.x,jx.y,jy.y);
    float2x2 C=mul(mul(J,float2x2(cov.x,cov.y,cov.y,cov.z)),transpose(J));
    float mid=0.5*(C[0][0]+C[1][1])+0.25, diff=0.5*(C[0][0]-C[1][1]);
    float r = length(float2(diff, C[0][1]));
    // Keep contact reflections sharp; allow longer rays to stretch along their projected slope axis.
    float spread = smoothstep(2, 32, H.z);
    float major = clamp(sqrt(max(mid + r, 0.25)), 0.5, lerp(3.0, 24.0, spread));
    float minor = clamp(sqrt(max(mid - r, 0.25)), 0.5, lerp(1.0, 5.0, spread));
    float angle = r > 1e-8 ? 0.5 * atan2(C[0][1], diff) : 0;
    float2 axis = float2(cos(angle), sin(angle));
    float lod = clamp(log2(max(minor, 1.0)), 0, 2.5);
    float2 edge = min(H.xy, 1 - H.xy) * size;
    float edgePad = clamp(major, 4, 20);
    float conf = H.w * smoothstep(edgePad, edgePad + (H.y < 0.5 ? 28 : 18), min(edge.x, edge.y)) *
                 (1 - smoothstep(0.45, 0.60, ocean.optics.z));
    if (conf <= 0) return 0;
    int2 center=min(int2(H.xy*size),int2(size)-1);
    float zs=SsrViewDepth(SolidDepth(center));
    float3 ng;
    bool hasNormal=SolidNormal(center,ng);
    // The center is a validated full-resolution receiver. Side taps may shape radiance,
    // but missing neighbours are not evidence against this intersection.
    float3 reference = opaqueColor.Load(int3(center, 0)).rgb;
    float3 sum = reference;
    float weights = 1;
    int pairs = ocean.ssr.y > 32 ? 2 : 1;
    [loop] for (int i = -pairs; i <= pairs; ++i) {
        if (i == 0) continue;
        float t = float(i) / pairs;
        float2 uvTap = H.xy + t * major * axis / size;
        if (any(uvTap < 0) || any(uvTap >= 1)) continue;
        int2 p = int2(uvTap * size);
        float d = SolidDepth(p);
        if (d >= 1 - 1e-6) continue;
        float3 n;
        float weight = exp(-2 * t * t) * (1 - smoothstep(0.08, 0.15 + 0.035 * zs,
                                                         abs(SsrViewDepth(d) - zs)));
        if (hasNormal && SolidNormal(p, n)) weight *= smoothstep(0.55, 0.9, dot(ng, n));
        if (weight <= 0) continue;
        float3 rgb = opaqueColor.Load(int3(p, 0)).rgb;
        if (lod >= 0.75) {
            float4 c = colorPyramid.SampleLevel(colorPyramidSampler, uvTap, max(lod - 1, 0));
            float mixWeight = smoothstep(0.75, 1.5, lod);
            float3 broad = c.rgb / max(c.a, 1e-4);
            float hot = max(max(broad.r, broad.g), broad.b);
            float limit = max(2, 4 * max(reference.r, max(reference.g, reference.b)));
            broad *= lerp(1, min(1, limit / max(hot, 1e-4)), 0.35 * (1 - conf) * smoothstep(1, 2.5, lod));
            // Blend in premultiplied space so sky coverage cannot dim the full-resolution tap.
            float coverage = lerp(1, c.a, mixWeight);
            rgb = lerp(rgb, broad * c.a, mixWeight) / max(coverage, 1e-4);
            weight *= coverage;
        }
        sum += weight * rgb;
        weights += weight;
    }
    return float4(sum / weights, conf);
}

// These taps are in water-pixel space. The color taps in FilterHit are in opaque receiver
// space: do not average the two domains, or silhouettes would again acquire a gray fringe.
struct WaterSupport {
    float waterWeight;
    float hitWeight;
    float bestWeight;
    float4 bestHit;
};

float NeighborCompatibility(int2 q, int2 extent, float depth, float3 n) {
    if (any(q < 0) || any(q >= extent)) return 0;
    float z = waterDepth.Load(int3(q, 0));
    if (z >= 1 - 1e-6) return 0;
    float dz = abs(SsrViewDepth(z) - depth);
    float plane = 1 - smoothstep(0.04 + 0.005 * depth, 0.12 + 0.025 * depth, dz);
    float3 nq = SsrOctDecode(waterGeom.Load(int3(q, 0)).xy);
    return plane * smoothstep(0.85, 0.98, dot(n, nq));
}

void AddWaterTap(int2 q, float weight, inout WaterSupport support) {
    if (weight <= 0) return;
    float4 h = hit.Load(int3(q, 0));
    support.waterWeight += weight;
    float contribution = weight * h.w;
    support.hitWeight += contribution;
    if (contribution > support.bestWeight) {
        support.bestHit = h;
        support.bestWeight = contribution;
    }
}

bool NearbyHit(int2 p, float2 invSize) {
    // Four 2x2 gathers cover the 3x3 footprint. Only a rejection test: borders and
    // water compatibility are enforced by the exact texel loads below.
    float2 uv = (p + 0.75) * invSize;
    float4 h = max(hit.GatherAlpha(hitSampler, uv - invSize),
                   hit.GatherAlpha(hitSampler, uv - float2(0, invSize.y)));
    h = max(h, hit.GatherAlpha(hitSampler, uv - float2(invSize.x, 0)));
    h = max(h, hit.GatherAlpha(hitSampler, uv));
    return any(h > 0);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy), extent = int2(ocean.ssrExtent.zw);
    if (any(p >= extent)) return;
    float z = waterDepth.Load(int3(p, 0));
    if (z >= 1 - 1e-6) { resolved[p] = 0; return; }
    float4 center = hit.Load(int3(p, 0));
    // Keep the hit diagnostic raw; the confidence view shows the reconstructed coverage.
    if (uint(ocean.foamOptics.w) == 14) {
        resolved[p] = float4(center.x, 1, center.y, center.w);
        return;
    }
    float depth = SsrViewDepth(z);
    float4 geom = waterGeom.Load(int3(p, 0));
    float3 n = SsrOctDecode(geom.xy);
    float sea = smoothstep(6, 12, ocean.foamTransport.z); // surface wind in m/s
    float wave = smoothstep(0.08, 0.32, length(n.xz) / max(0.15, n.y) + 0.25 * ocean.optics.z);
    float wide = sea * wave * smoothstep(4, 16, depth);
    if (center.w == 0 && wide == 0 && !NearbyHit(p, rcp(float2(extent)))) {
        resolved[p] = 0;
        return;
    }

    WaterSupport support = {1, center.w, center.w, center};
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0) continue;
            int2 direction = int2(x, y), nearPixel = p + direction;
            float nearWeight = NeighborCompatibility(nearPixel, extent, depth, n);
            if (nearWeight <= 0) continue;
            float gaussian = exp(-0.5 * (x*x + y*y));
            AddWaterTap(nearPixel, gaussian * nearWeight * (1 - wide), support);
            // Crossfade adjacent integer footprints instead of rounding a fractional stride.
            // The intervening texel must also be water: never jump over a thin strip of coast.
            if (wide > 0) {
                int2 farPixel = nearPixel + direction;
                float farWeight = NeighborCompatibility(farPixel, extent, depth, n);
                AddWaterTap(farPixel, gaussian * min(nearWeight, farWeight) * wide, support);
            }
        }
    }
    if (support.hitWeight <= 1e-4) { resolved[p] = 0; return; }
    float4 representative = support.bestHit;
    representative.w = saturate(support.hitWeight / support.waterWeight);
    resolved[p] = FilterHit(id.xy, geom, z, representative);
}
