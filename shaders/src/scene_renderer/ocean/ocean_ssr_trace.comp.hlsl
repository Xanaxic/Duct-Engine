#include "ocean_ssr_compute.hlsli"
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
Texture2D<float> hizPyramid : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState hizPyramidSampler : register(s5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s6, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> hit : register(u7, space0);

float3 WaveBoundary(float2 q, float distance) {
    float3 p = float3(q.x, ocean.optics.x, q.y);
    [unroll] for (uint c = 0; c < 4; ++c) {
        float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        float lod = clamp(log2(max(1e-6, 2 * distance * ocean.projection.y * ocean.lighting.w /
                                   (kLengths[c] * ocean.projection.x))), 0, 8);
        p += ocean.optics.y * fade *
             displacement.SampleLevel(displacementSampler, float3(q / kLengths[c], c), lod).xyz;
    }
    return p;
}
float AboveWaterWeight(float3 x, float distance) {
    float dy = x.y - ocean.optics.x, band = ocean.ssr.z + 0.05;
    if (dy < -band) return 0;
    if (dy > band) return 1;
    float2 q = x.xz;
    [unroll] for (uint j = 0; j < 3; ++j) q += x.xz - WaveBoundary(q, distance).xz;
    float3 wave = WaveBoundary(q, distance);
    float tolerance = max(0.18, 0.06 * band);
    float convergence = 1 - smoothstep(0.5 * tolerance, tolerance, length(wave.xz - x.xz));
    return convergence * smoothstep(-0.08, 0.14, x.y - wave.y);
}
float4 Trace(uint2 id) {
    const float z = waterDepth.Load(int3(id, 0));
    if (z >= 1 - 1e-6 || SsrViewDepth(z) > ocean.ssr.w) return 0;
    float2 size = ocean.ssrExtent.xy, uv = (id + 0.5) / ocean.ssrExtent.zw;
    float3 P = SsrWorld(uv, z), V = SsrEye(uv);
    float3 R = reflect(-V, SsrOctDecode(waterGeom.Load(int3(id, 0)).xy));
    float facing = 1 - smoothstep(0.55, 0.85, dot(R, V));
    facing *= smoothstep(-0.03, 0.08, R.y);
    if (facing <= 0) return 0;
    float footprint = length(SsrWorld(uv + float2(1 / size.x, 0), z) - P);
    float3 start = P + max(0.015, footprint) * (R + float3(0, 0.5, 0));
    float4 a = mul(ocean.vp, float4(start, 1)), b = mul(ocean.vp, float4(start + R * ocean.ssr.w, 1));
    // Clip against view near and far before division (clip.z is the near-plane equation).
    if (a.z <= 0 && b.z <= 0) return 0;
    if (a.z < 0) a = lerp(a, b, -a.z / (b.z-a.z));
    if (b.z < 0) b = lerp(a, b, a.z / (a.z-b.z));
    if (b.z > b.w) b = lerp(a, b, (a.w-a.z) / ((b.z-b.w) + (a.w-a.z)));
    if (min(a.w,b.w) <= 0) return 0;
    float3 A = a.xyz/a.w, B = b.xyz/b.w;
    A.xy = (A.xy * 0.5 + 0.5) * size;
    B.xy = (B.xy * 0.5 + 0.5) * size;
    float3 D = B - A;
    float travel = max(abs(D.x), abs(D.y));
    if (travel < 1) return 0;
    float epsilon = 0.001 / travel;
    uint w,h,levels;
    hizPyramid.GetDimensions(0,w,h,levels);
    int level = min(2, int(levels)-1);
    float t = 0, lastFront = -1;
    [loop] for (uint step = 0; step < uint(ocean.ssr.y) && t < 1; ++step) {
        float3 p = A + t * D;
        if (any(p.xy < 0) || any(p.xy >= size)) break;
        int shift = level + 1;
        int2 cell = int2(p.xy) >> shift;
        float2 edge = float2((cell + int2(D.x > 0, D.y > 0)) << shift);
        float2 dt = float2(abs(D.x) > 1e-7 ? (edge.x-p.x)/D.x : 2,
                           abs(D.y) > 1e-7 ? (edge.y-p.y)/D.y : 2);
        float exitT = min(1.0, t + max(0.0,min(dt.x,dt.y)));
        float exitZ = A.z + exitT * D.z;
        float minZ = level >= 0 ? hizPyramid.Load(int3(cell,level)) : SolidDepth(cell);
        if (max(p.z,exitZ) < minZ || (level < 0 && minZ >= 1-1e-6)) {
            lastFront = max(t, exitT-epsilon);
            t = exitT + epsilon;
            level = min(int(levels)-1, level+1);
            continue;
        }
        if (level >= 0) { --level; continue; }
        // At a full-resolution texel the receiver is constant. Also bracket a lateral
        // surface entry across the last pixel boundary, but never accept a distant silhouette.
        bool samePixel = (p.z-minZ)*(exitZ-minZ) <= 0;
        if (samePixel || (lastFront >= 0 && p.z >= minZ)) {
            float lo = samePixel ? t : lastFront, hi = samePixel ? exitT : t;
            bool front = !samePixel || p.z <= minZ;
            [unroll] for (uint k=0;k<4;++k) {
                float mid=(lo+hi)*0.5;
                float3 q=A+D*mid;
                bool s = SsrViewDepth(q.z) < SsrViewDepth(SolidDepth(int2(q.xy)));
                if (front == s) lo=mid; else hi=mid;
            }
            float3 qHit = A + hi * D;
            int2 hitCell = clamp(int2(qHit.xy), 0, int2(size) - 1);
            float hitDepth = SolidDepth(hitCell);
            float2 hitUv = (hitCell + 0.5) / size;
            float zs = SsrViewDepth(hitDepth);
            float err = abs(SsrViewDepth(qHit.z) - zs);
            float tau = clamp(0.06 + 0.025 * zs + 1.5 * footprint, 0.06, 1.5);
            if (hitDepth < 1 - 1e-6 && err < tau) {
                bool silhouette = false;
                if (!samePixel && err > 0.45 * tau) {
                    [unroll] for (uint j = 0; j < 4; ++j) {
                        int2 off = j < 2 ? int2(j == 0 ? 1 : -1, 0) : int2(0, j == 2 ? 1 : -1);
                        silhouette |= abs(SsrViewDepth(SolidDepth(hitCell + off)) - zs) >= tau;
                    }
                }
                float3 X = SsrWorld(hitUv, hitDepth), Ng;
                float normalWeight = SolidNormal(hitCell, Ng) ? smoothstep(0.08, 0.25, dot(Ng, -R)) : 1;
                if (!silhouette && normalWeight > 0) {
                    float waterWeight = AboveWaterWeight(X, length(X - SsrWorld(uv, 0)));
                    if (waterWeight > 0)
                        return float4(hitUv, length(X - P), facing * normalWeight * waterWeight *
                                      (1 - smoothstep(0.65 * tau, tau, err)));
                }
            }
        }
        t = exitT + epsilon;
        lastFront = -1;
        level = 0;
    }
    return 0;
}
[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {
    if (all(id.xy < uint2(ocean.ssrExtent.zw))) hit[id.xy] = Trace(id.xy);
}
