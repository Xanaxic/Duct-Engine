// Test inputs only; all interpolation and visibility calculations are production code.
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
static uint queryCase = 0;
uint4 Counts() { return (queryCase == 1 || queryCase == 3) ? uint4(1, 2, 1, 1) : uint4(2, 2, 2, 1); }
float4 Energy(float2 uv) {
    uint4 counts = Counts();
    int index = int(uv.y * counts.x * counts.y * counts.z);
    float value = queryCase == 0 ? ((index / 2) % 2 == 0 ? 10.0 : 1.0) : float(index);
    return float4(value.xxx, 1);
}
#define DUCT_GI_FLOAT2 float2
#define DUCT_GI_FLOAT3 float3
#define DUCT_GI_FLOAT4 float4
#define DUCT_GI_INT3 int3
#define DUCT_GI_MIN float4(-1, -1, -1, 2)
#define DUCT_GI_MAX float4(1, 1, 1, .02)
#define DUCT_GI_COUNTS Counts()
#define DUCT_GI_GEOMETRY uint4(1, 64, 0, 0)
#define DUCT_GI_VIEW_BIAS 0.0
#define DUCT_GI_INSIDE(p) (all(p >= -1) && all(p <= 1))
#define DUCT_GI_E(uv) Energy(uv)
#define DUCT_GI_G(uv) (queryCase == 0 ? float2(.4, .18) : float2(1, 1))
#define DUCT_GI_P(x, y) float4(0, 0, 0, 1)
#include "../../../shaders/src/common/irradiance_volume.inc"
[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    queryCase = id.x;
    float3 normal = float3(0, 1, 0);
    if (queryCase == 0) {
        float3 p = float3(0, -.1, 0);
        float3 a = SampleIrradianceVolume(p, normal, normal, float3(1, 0, 0), normal, 1, false).irradiance;
        float3 b = SampleIrradianceVolume(p, normal, normal, float3(-1, 0, 0), normal, 1, false).irradiance;
        output[id.x] = float4(a.x, b.x, 0, 0);
    } else if (queryCase == 1) {
        normal = float3(.8, .6, 0);
        output[id.x] = float4(SampleIrradianceVolume(float3(-.5, 0, 0), normal, normal,
                                 float3(0, 0, 0), normal, 1, false).irradiance, 0);
    } else if (queryCase == 2) {
        output[id.x] = float4(IsInsideIrradianceVolume(float3(0, -1.01, 0)) ? 1 : 0,
                              0, 0, 0);
    } else {
        float3 p = float3(-.5, 0, 0);
        normal = float3(.8, .6, 0);
        float a = SampleIrradianceVolume(p, normal, normalize(float3(1, 1, 0)),
            float3(0, 0, 0), normal, 1, false).irradiance.x;
        float b = SampleIrradianceVolume(p, normal, normalize(float3(-1, -1, 0)),
            float3(0, 0, 0), normal, 1, false).irradiance.x;
        output[id.x] = float4(a, b, 0, 0);
    }
}
