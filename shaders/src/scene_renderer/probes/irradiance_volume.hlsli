#include "../../common/irradiance_volume_constants.inc"
struct IrradianceRegionUniforms {
    float4 irradianceBoxMinDmax;
    float4 irradianceBoxMaxBias;
    uint4 irradianceCountsColumns;
    uint4 irradianceGeometryColumnsRows;
    float4 energyMapping;
    float4 geometryMapping;
    uint4 offsets;
};
#ifdef DUCT_FROXEL_IRRADIANCE
#ifdef __spirv__
[[vk::binding(13, 0)]]
#endif
cbuffer IrradianceVolumeUniforms : register(b13, space0) {
#else
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(1, 0)]]
#endif
cbuffer IrradianceVolumeUniforms : register(b1, space0) {
#endif
    uint4 irradianceCountPreview;
    IrradianceRegionUniforms irradianceRegions[DUCT_IRRADIANCE_VOLUME_SLOTS];
};
static uint irradianceRegion = 0;
bool SelectIrradianceRegion(float3 p) {
    for (uint i = 0; i < irradianceCountPreview.x; ++i) {
        const float roundoff = asfloat(irradianceRegions[i].offsets.y);
        if (all(p >= irradianceRegions[i].irradianceBoxMinDmax.xyz - roundoff) &&
            all(p <= irradianceRegions[i].irradianceBoxMaxBias.xyz + roundoff)) {
            irradianceRegion = i;
            return true;
        }
    }
    return false;
}
#define irradianceBoxMinDmax irradianceRegions[irradianceRegion].irradianceBoxMinDmax
#define irradianceBoxMaxBias irradianceRegions[irradianceRegion].irradianceBoxMaxBias
#define irradianceCountsColumns irradianceRegions[irradianceRegion].irradianceCountsColumns
#define irradianceGeometryColumnsRows irradianceRegions[irradianceRegion].irradianceGeometryColumnsRows
#define DUCT_GI_SELECT(p) SelectIrradianceRegion(p)
#ifdef DUCT_FROXEL_IRRADIANCE
#ifdef __spirv__
[[vk::binding(14, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceEnergyAtlas : register(t14, space0);
#ifdef __spirv__
[[vk::binding(14, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceEnergyAtlasSampler : register(s14, space0);
#ifdef __spirv__
[[vk::binding(15, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceGeometryAtlas : register(t15, space0);
#ifdef __spirv__
[[vk::binding(15, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceGeometryAtlasSampler : register(s15, space0);
#ifdef __spirv__
[[vk::binding(16, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceProbeData : register(t16, space0);
#ifdef __spirv__
[[vk::binding(16, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceProbeDataSampler : register(s16, space0);
#else
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceEnergyAtlas : register(t2, space0);
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceEnergyAtlasSampler : register(s2, space0);
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceGeometryAtlas : register(t3, space0);
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceGeometryAtlasSampler : register(s3, space0);
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D irradianceProbeData : register(t4, space0);
#if defined(__spirv__) && defined(DUCT_FORWARD_COLOR_IRRADIANCE)
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceProbeDataSampler : register(s4, space0);
#endif
#define DUCT_GI_INSIDE(p) (all(p >= irradianceBoxMinDmax.xyz) && all(p <= irradianceBoxMaxBias.xyz))
#define DUCT_GI_FLOAT2 float2
#define DUCT_GI_FLOAT3 float3
#define DUCT_GI_FLOAT4 float4
#define DUCT_GI_INT3 int3
#define DUCT_GI_MIN irradianceBoxMinDmax
#define DUCT_GI_MAX irradianceBoxMaxBias
#define DUCT_GI_COUNTS irradianceCountsColumns
#define DUCT_GI_GEOMETRY irradianceGeometryColumnsRows
#define DUCT_GI_VIEW_BIAS asfloat(irradianceGeometryColumnsRows.z)
#define DUCT_GI_E(uv) irradianceEnergyAtlas.SampleLevel(irradianceEnergyAtlasSampler, (uv) * irradianceRegions[irradianceRegion].energyMapping.xy + irradianceRegions[irradianceRegion].energyMapping.zw, 0)
#define DUCT_GI_G(uv) irradianceGeometryAtlas.SampleLevel(irradianceGeometryAtlasSampler, (uv) * irradianceRegions[irradianceRegion].geometryMapping.xy + irradianceRegions[irradianceRegion].geometryMapping.zw, 0).rg
#define DUCT_GI_P(pixelX, pixelY) irradianceProbeData.Load(int3(pixelX, (pixelY) + irradianceRegions[irradianceRegion].offsets.x, 0))
#include "../../common/irradiance_volume.inc"
