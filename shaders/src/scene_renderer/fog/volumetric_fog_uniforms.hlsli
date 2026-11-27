#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer VolumetricFogUniforms : register(b0, space0) {
    float4x4 currentInverseViewProjection;
    float4x4 previousViewProjection;
    float4 currentEyeNear;
    float4 previousEyeNear;
    float4 distanceAnisotropyExtinction;
    uint4 gridHistory;
    float4 jitterHistoryWeight;
    float4 sunDirectionScattering;
    float4 sunIrradianceInscattering;
    float4 ambientScale;
};

#include "froxel_depth.inc"

float3 FroxelRay(float2 q) {
    float4 farPoint = mul(currentInverseViewProjection, float4(q * 2.0 - 1.0, 1.0, 1.0));
    return normalize(farPoint.xyz / farPoint.w - currentEyeNear.xyz);
}
