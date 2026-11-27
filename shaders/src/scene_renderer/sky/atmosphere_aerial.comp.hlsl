#include "../../../../engine/rendering/scene_renderer/physical_atmosphere_shared.h"

static const uint2 kTauSize = uint2(256, 64);
static const uint2 kMultiSize = uint2(32, 32);
#define ATM_USE_MULTIPLE_LUT
#include "physical_sky_lookup.hlsli"

struct AerialParameters {
    float4 originOrtho;
    float4 farOriginDistance;
    float4 farXAxisHaze;
    float4 farYAxisOzone;
    float4 sunDirection;
    float4 groundAlbedo;
    float4 irradiance;
};
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<AerialParameters> parameters;
#else
ConstantBuffer<AerialParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> aerialRadiance : register(u2, space0);
#ifndef DUCT_FROXEL_MEDIUM
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> aerialOpticalDepth : register(u3, space0);
#endif

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const float2 uv = id.xy / 31.0;
    const float3 delta = uv.x * parameters.farXAxisHaze.xyz + uv.y * parameters.farYAxisOzone.xyz;
    const float3 origin = parameters.originOrtho.xyz + (parameters.originOrtho.w != 0 ? delta : 0.0);
    const float3 ray = normalize(parameters.farOriginDistance.xyz + delta - origin);
    const float h = max(kReferenceHeightKm, origin.y * 0.001);
    const AtmosPath path = AtmosIntersect(h, ray.y);
    const float3 sun = parameters.sunDirection.xyz;
    const float c = clamp(dot(ray, sun), -1.0, 1.0);
    const float phaseR = AtmosRayleighPhase(c), phaseM = AtmosMiePhase(c);
    const AtmosMedium medium = {parameters.farXAxisHaze.w, parameters.farYAxisOzone.w,
                                 parameters.groundAlbedo.xyz};
    const AtmosLookup lookup = {0u};
    float3 light = 0.0, tau = 0.0;
    const float distanceLog = log(1.0 + parameters.farOriginDistance.w / 100.0);
    float left = path.start;
    for (uint k = 0; k < 32; ++k) {
        if (k != 0 && path.end > left) {
            const float right = min(path.end, 0.1 * (exp(distanceLog * (k / 31.0)) - 1.0));
            if (right > left) {
                const float deltaHeight = AtmosHeightAt(h, ray.y, right) -
                                          AtmosHeightAt(h, ray.y, left);
                const uint steps = uint(clamp(ceil(max(abs(deltaHeight) / 0.75,
                                                       (right - left) / 10.0)), 1.0, 16.0));
                const float ds = (right - left) / steps;
                for (uint i = 0; i < steps; ++i) {
                    const float d = left + (i + 0.5) * ds;
                    const float height = AtmosHeightAt(h, ray.y, d);
                    const float sunMu = ((kGroundKm + h) * sun.y + d * c) / (kGroundKm + height);
                    const AtmosCoefficients m = AtmosDensity(medium, height);
                    light += AtmosProduct(AtmosSegmentWeight(AtmosExpNegative(tau), m.extinction, ds),
                        AtmosIncidentSource(lookup, m, height, sunMu, phaseR, phaseM, true));
                    tau += m.extinction * ds;
                }
                left = right;
            }
        }
        const uint2 dst = id.xy + 32 * uint2(k % 8, k / 8);
        const float3 radiance = light * parameters.irradiance.rgb;
        const float scale = 65000.0 / max(65000.0, max(radiance.r, max(radiance.g, radiance.b)));
        aerialRadiance[dst] = float4(radiance * scale, 0.0);
#ifdef DUCT_FROXEL_MEDIUM
        aerialRadiance[dst + uint2(0, 128)] = float4(tau, 0.0);
#else
        aerialOpticalDepth[dst] = float4(tau, 0.0);
#endif
    }
}
