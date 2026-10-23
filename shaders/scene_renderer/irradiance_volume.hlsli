cbuffer IrradianceVolumeUniforms : register(b1, space0) {
    float4 irradianceBoxMinDmax;
    float4 irradianceBoxMaxBias;
    uint4 irradianceCountsColumns;
};
Texture2D irradianceEnergyAtlas : register(t2, space0);
SamplerState irradianceEnergyAtlasSampler : register(s2, space0);
Texture2D irradianceDistanceAtlas : register(t3, space0);
SamplerState irradianceDistanceAtlasSampler : register(s3, space0);
Texture2D irradianceProbeData : register(t4, space0);
SamplerState irradianceProbeDataSampler : register(s4, space0);
#define DUCT_GI_INSIDE(p) (all(p >= irradianceBoxMinDmax.xyz) && all(p <= irradianceBoxMaxBias.xyz))
#define DUCT_GI_FLOAT2 float2
#define DUCT_GI_FLOAT3 float3
#define DUCT_GI_FLOAT4 float4
#define DUCT_GI_INT3 int3
#define DUCT_GI_MIN irradianceBoxMinDmax
#define DUCT_GI_MAX irradianceBoxMaxBias
#define DUCT_GI_COUNTS irradianceCountsColumns
#define DUCT_GI_E(uv) irradianceEnergyAtlas.SampleLevel(irradianceEnergyAtlasSampler, uv, 0)
#define DUCT_GI_M(uv) irradianceDistanceAtlas.SampleLevel(irradianceDistanceAtlasSampler, uv, 0).rg
#define DUCT_GI_P(x, y) irradianceProbeData.Load(int3(x, y, 0))
#include "../common/irradiance_volume.inc"
