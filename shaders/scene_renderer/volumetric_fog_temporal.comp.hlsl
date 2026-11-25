#include "volumetric_fog_uniforms.hlsli"

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> currentSource : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState currentSampler : register(s1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> previousSource : register(t2);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState previousSampler : register(s2);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
#endif
RWTexture3D<float4> temporalSource : register(u3);

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id >= gridHistory.xyz)) return;
    float4 current = currentSource.Load(int4(id, 0));
    if (current.a == 0 || gridHistory.w == 0) {
        temporalSource[id] = current;
        return;
    }
    if (ambientScale.w != 0.0) {
        temporalSource[id] = lerp(current, previousSource.Load(int4(id, 0)), jitterHistoryWeight.w);
        return;
    }
    float3 currentUvw = (float3(id) + 0.5) / float3(gridHistory.xyz);
    float radial = FroxelDistance(float(id.z) + 0.5, currentEyeNear.w, ambientScale.z);
    float3 world = currentEyeNear.xyz + FroxelRay(currentUvw.xy) * radial;
    float4 previous = mul(previousViewProjection, float4(world, 1));
    if (previous.w <= 0.0) {
        temporalSource[id] = current;
        return;
    }
    float k = FroxelCoordinate(length(world - previousEyeNear.xyz), previousEyeNear.w,
                               ambientScale.z);
    float3 uvw = float3(previous.xy / previous.w * 0.5 + 0.5, k / DUCT_FROXEL_DEPTH);
    if (uvw.z <= 0 || any(uvw < 0) || any(uvw > 1)) {
        temporalSource[id] = current;
        return;
    }
    float4 history = previousSource.SampleLevel(previousSampler, uvw, 0.0);
    float motion = length((uvw - currentUvw) * float3(gridHistory.xyz));
    float4 minN = current, maxN = current;
    // Take moments around the center to avoid losing variance in near-uniform bright fog.
    float4 sumDelta = 0.0, sumDeltaSq = 0.0;
    [unroll] for (int axis = 0; axis < 3; ++axis) {
        int3 delta = int3(0, 0, 0);
        delta[axis] = 1;
        float4 a = currentSource.Load(int4(max(int3(id) - delta, 0), 0));
        float4 b = currentSource.Load(int4(min(int3(id) + delta, int3(gridHistory.xyz) - 1), 0));
        minN = min(minN, min(a, b));
        maxN = max(maxN, max(a, b));
        a -= current;
        b -= current;
        sumDelta += a + b;
        sumDeltaSq += a * a + b * b;
    }
    const float4 meanDelta = sumDelta / 7.0;
    const float4 m1 = current + meanDelta;
    const float4 sigma = sqrt(max(sumDeltaSq / 7.0 - meanDelta * meanDelta, 0.0));
    const float4 lo = max(0.0, max(minN, m1 - 1.25 * sigma));
    const float4 hi = max(lo, min(maxN, m1 + 1.25 * sigma));
    const float4 clipped = clamp(history, lo, hi);
    const float4 rejection = saturate(abs(history - clipped) / max(maxN - minN, 1.0e-4));
    const float disagreement = max(max(rejection.x, rejection.y), max(rejection.z, rejection.w));
    const float blend = lerp(0.80, 0.56, max(smoothstep(0.0, 2.0, motion), disagreement));
    temporalSource[id] = lerp(current, clipped, blend);
}
