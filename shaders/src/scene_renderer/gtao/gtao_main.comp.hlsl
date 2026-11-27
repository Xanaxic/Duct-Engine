#include "gtao_parameters.hlsli"

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<GtaoParameters> parameters;
#else
ConstantBuffer<GtaoParameters> parameters : register(b0, space1);
#endif
#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> workingDepth : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState pointClamp : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneViewNormalSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("r8")]]
#endif
RWTexture2D<float> workingAOTerm : register(u2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("r8")]]
#endif
RWTexture2D<float> workingEdges : register(u3, space0);

static const float kPi = 3.14159265358979323846;
static const float kHalfPi = 0.5 * kPi;
static const float kLengthEpsilon = 1e-6;

float InterleavedGradientNoise(uint2 pixel) {
    // Jimenez IGN with a Q0.32 phase (round(2^32 * (0.06711056, 0.00583715))).
    // Wrap before converting to float so large coordinates retain fractional precision.
    const uint phase = pixel.x * 288237660u + pixel.y * 25070368u;
    return frac(float(phase >> 8u) * (52.9829189 / 16777216.0));
}

float2 GtaoNoise(uint2 pixel) {
    const float2 gradient = float2(InterleavedGradientNoise(pixel),
                                   InterleavedGradientNoise(pixel.yx + uint2(19u, 47u)));
    // A per-pixel PCG phase jitter breaks IGN's long straight-line correlations.
    const uint state = (pixel.x ^ (pixel.y << 16u)) * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    const uint bits = (word >> 22u) ^ word;
    const float2 jitter = float2(bits & 0xffffu, bits >> 16u) / 65536.0;
    const float2 spatial = frac(gradient + 0.75 * jitter);
    if (parameters.projection.y == 0u)
        return spatial;
    const float t = float(parameters.projection.y & 63u);
    const float2 phase = frac(t * float2(0.75487766624669276, 0.56984029099805327));
    return frac(spatial + phase);
}

float3 ViewPosition(int2 pixel, float z) {
    const float2 uv = (float2(pixel) + 0.5) / float2(parameters.extent.xy);
    const float2 ndc = 2.0 * uv - 1.0;
    const float w = parameters.projection.x != 0 ? z : 1.0;
    return float3((ndc + parameters.inverseProjectionXY.zw) *
                  parameters.inverseProjectionXY.xy * w, -z);
}

float Horizon(int2 p, int2 offset, float mip, float3 center, float3 V, float low) {
    const int2 q = p + offset;
    if (any(q < 0) || any(q >= int2(parameters.extent.xy)) || all(q == p) ||
        sceneViewNormal.Load(int3(q, 0)).a < 0.5)
        return low;
    const float2 uv = (float2(q) + 0.5) / float2(parameters.extent.zw);
    const float3 delta = ViewPosition(q, workingDepth.SampleLevel(pointClamp, uv, mip)) - center;
    const float distance = length(delta);
    if (distance <= kLengthEpsilon)
        return low;
    const float dThin = length(float3(delta.xy, 1.35 * delta.z));
    const float R = parameters.depthRadiusIntensity.z;
    const float w = saturate((R - dThin) / (kGtaoFalloff * R));
    return lerp(low, dot(delta / distance, V), w);
}

float Arc(float h, float n, float cN) {
    return (cN + 2.0 * h * sin(n) - cos(2.0 * h - n)) * 0.25;
}

float LoadDepth(int2 p) {
    return workingDepth.Load(int3(ClampGtaoPixel(p, parameters.extent.xy), 0));
}

float PackEdges(int2 p, float z) {
    const float4 d = float4(LoadDepth(p + int2(-1, 0)), LoadDepth(p + int2(1, 0)),
                            LoadDepth(p + int2(0, -1)), LoadDepth(p + int2(0, 1))) - z;
    const float lr = (d.y - d.x) * 0.5;
    const float tb = (d.w - d.z) * 0.5;
    const float4 e = saturate(1.25 - min(abs(d), abs(d + float4(lr, -lr, tb, -tb))) /
                            (0.011 * max(z, 1e-5)));
    const uint4 k = clamp(uint4(round(2.9 * e)), 0u, 3u);
    return float((k.x << 6u) | (k.y << 4u) | (k.z << 2u) | k.w) / 255.0;
}

void CSMainPass(uint2 id) {
    if (any(id >= parameters.extent.xy))
        return;
    const int2 p = int2(id);
    float3 N;
    if (!DecodeSceneViewNormal(sceneViewNormal.Load(int3(p, 0)), N)) {
        workingAOTerm[p] = 1.0;
        workingEdges[p] = 0.0;
        return;
    }
    const float Z = LoadDepth(p);
    workingEdges[p] = PackEdges(p, Z);
    const float R = parameters.depthRadiusIntensity.z;
    const bool perspective = parameters.projection.x != 0u;
    const float3 V = perspective ? normalize(-ViewPosition(p, Z)) : float3(0, 0, 1);
    const float Zb = max(0.0, Z - min(1e-5 * Z, 0.01 * R));
    const float3 Qb = ViewPosition(p, Zb);
    const float wScale = perspective ? max(Z, 1e-5) : 1.0;
    const float2 scale = 2.0 * wScale * abs(parameters.inverseProjectionXY.xy) /
                         float2(parameters.extent.xy);
    const float2 noise = GtaoNoise(id);
    const float3 B1 = normalize(float3(V.z, 0.0, -V.x));
    const float3 B2 = cross(V, B1);
    const float invVz = 1.0 / max(V.z, 1e-5);
    float sumSlices = 0.0;
    [unroll] for (uint slice = 0; slice < 3; ++slice) {
        const float phi = kPi * (float(slice) + noise.x) / 3.0;
        const float3 T = cos(phi) * B1 + sin(phi) * B2;
        const float2 Dxy = T.xy - (T.z * invVz) * V.xy;
        const float2 omega = R * float2(Dxy.x, -Dxy.y) / scale;
        const float3 A = cross(T, V);
        const float3 Np = N - dot(N, A) * A;
        const float ell = length(Np);
        if (ell <= kLengthEpsilon)
            continue;
        const float cN = saturate(dot(Np, V) / ell);
        const float n = sign(dot(T, Np)) * acos(clamp(cN, -1.0, 1.0));
        const float lowPlus = cos(n + kHalfPi);
        const float lowMinus = cos(n - kHalfPi);
        float Hplus = lowPlus;
        float Hminus = lowMinus;
        // Keep the guarded texture reads in a loop for D3D12 GPU-based validation.
        [loop] for (uint step = 0; step < 3; ++step) {
            const float j = frac(noise.y + float(slice + 3u * step) * 0.6180339887498948);
            const float u = pow((float(step) + j) / 3.0, 2.0) +
                            1.3 / max(length(omega), kLengthEpsilon);
            const float2 offset = u * omega;
            const float mip = round(clamp(log2(max(length(offset), kLengthEpsilon)) - 3.30, 0.0, 4.0));
            // Bound the integer conversion without moving off-screen samples into the view.
            const float2 limit = float2(parameters.extent.xy) + 1.0;
            const int2 stepOffset = int2(clamp(round(offset), -limit, limit));
            Hplus = max(Hplus, Horizon(p, stepOffset, mip, Qb, V, lowPlus));
            Hminus = max(Hminus, Horizon(p, -stepOffset, mip, Qb, V, lowMinus));
        }
        const float hMinus = clamp(-acos(clamp(Hminus, -1.0, 1.0)), n - kHalfPi, n + kHalfPi);
        const float hPlus = clamp(acos(clamp(Hplus, -1.0, 1.0)), n - kHalfPi, n + kHalfPi);
        sumSlices += lerp(ell, 1.0, 0.05) * (Arc(hMinus, n, cN) + Arc(hPlus, n, cN));
    }
    const float raw = (sumSlices + 0.5 * saturate((10.0 - R / scale.x) / 100.0)) / 3.0;
    workingAOTerm[p] = QuantizeGtaoUNorm(raw / 1.5);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    CSMainPass(id.xy);
}
