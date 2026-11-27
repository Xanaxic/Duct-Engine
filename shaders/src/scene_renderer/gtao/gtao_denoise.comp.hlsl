#include "gtao_parameters.hlsli"

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<GtaoParameters> parameters;
#else
ConstantBuffer<GtaoParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> workingAOTerm : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState workingAOSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> workingEdges : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState workingEdgesSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneViewNormalSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> workingDepth : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState workingDepthSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("r8")]]
#endif
RWTexture2D<float> sceneGtao : register(u4, space0);

struct Neighbour {
    float term;
    float depth;
    bool covered;
};

Neighbour ReadNeighbour(int2 p) {
    const int3 coord = int3(ClampGtaoPixel(p, parameters.extent.xy), 0);
    Neighbour s;
    s.term = workingAOTerm.Load(coord);
    s.depth = workingDepth.Load(coord);
    s.covered = sceneViewNormal.Load(coord).a >= 0.5;
    return s;
}

float4 ReadEdges(int2 p) {
    const uint b = uint(floor(workingEdges.Load(int3(ClampGtaoPixel(p, parameters.extent.xy), 0)) * 255.0 + 0.5));
    return float4((b >> 6u) & 3u, (b >> 4u) & 3u, (b >> 2u) & 3u, b & 3u) / 3.0;
}

bool Connected(Neighbour a, Neighbour b) {
    return a.covered && b.covered && abs(a.depth - b.depth) <= parameters.depthRadiusIntensity.z;
}

float CrossPath(bool on, Neighbour a, Neighbour target, float firstWeight, float secondEdge) {
    return on && Connected(a, target) ? firstWeight * secondEdge : 0.0;
}

void DenoisePixel(uint2 id) {
    if (any(id >= parameters.extent.xy))
        return;
    const int2 p = int2(id);
    const Neighbour c = ReadNeighbour(p);
    if (!c.covered) {
        sceneGtao[p] = 1.0;
        return;
    }

    const int2 L = p + int2(-1, 0), R = p + int2(1, 0);
    const int2 T = p + int2(0, -1), B = p + int2(0, 1);
    const Neighbour l = ReadNeighbour(L), r = ReadNeighbour(R);
    const Neighbour t = ReadNeighbour(T), b = ReadNeighbour(B);
    const Neighbour tl = ReadNeighbour(p + int2(-1, -1)), tr = ReadNeighbour(p + int2(1, -1));
    const Neighbour bl = ReadNeighbour(p + int2(-1, 1)), br = ReadNeighbour(p + int2(1, 1));
    const float4 ec = ReadEdges(p), el = ReadEdges(L), er = ReadEdges(R);
    const float4 et = ReadEdges(T), eb = ReadEdges(B);
    const bool cl = Connected(c, l), cr = Connected(c, r), ct = Connected(c, t), cb = Connected(c, b);
    const float4 connected = float4(cl, cr, ct, cb);
    float4 w = connected * ec * float4(el.y, er.x, et.w, eb.z);
    const float leak = (0.5 / 1.5) * saturate(1.5 - dot(w, 1.0.xxxx));
    w = connected * saturate(w + leak);

    const float4 diag = 0.425 * float4(
        CrossPath(cl, l, tl, w.x, el.z) + CrossPath(ct, t, tl, w.z, et.x),
        CrossPath(ct, t, tr, w.z, et.y) + CrossPath(cr, r, tr, w.y, er.z),
        CrossPath(cb, b, bl, w.w, eb.x) + CrossPath(cl, l, bl, w.x, el.w),
        CrossPath(cr, r, br, w.y, er.w) + CrossPath(cb, b, br, w.w, eb.y));
    const float blurBeta = 1.2;
    const float filtered = (blurBeta * c.term + dot(w, float4(l.term, r.term, t.term, b.term)) +
                            dot(diag, float4(tl.term, tr.term, bl.term, br.term))) /
                           (blurBeta + dot(w, 1.0.xxxx) + dot(diag, 1.0.xxxx));
    const float V = max(0.03, pow(saturate(1.5 * filtered), 2.2));
    sceneGtao[p] = QuantizeGtaoUNorm(lerp(1.0, V, parameters.depthRadiusIntensity.w));
}

void CSDenoisePass(uint2 id) {
    const uint2 pixel = uint2(2u * id.x, id.y);
    DenoisePixel(pixel);
    DenoisePixel(pixel + uint2(1, 0));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    CSDenoisePass(id.xy);
}
