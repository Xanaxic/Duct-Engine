#include "../../common/duct_d3d12_clip_space.hlsli"
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};
#define DUCT_FRAME_IRRADIANCE
#include "irradiance_volume.hlsli"
struct Output {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 ndc : TEXCOORD0;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    nointerpolation float4 centerRadius : TEXCOORD1;
#ifdef __spirv__
[[vk::location(2)]]
#endif
    nointerpolation uint index : TEXCOORD2;
#ifdef __spirv__
[[vk::location(3)]]
#endif
    nointerpolation float valid : TEXCOORD3;
};
static const float2 corners[6] = {float2(0,0), float2(1,0), float2(1,1),
                                float2(1,1), float2(0,1), float2(0,0)};
Output main(uint vertex : SV_VertexID, uint index : SV_InstanceID) {
    irradianceRegion = irradianceCountPreview.y;
    uint3 counts = irradianceCountsColumns.xyz;
    float3 spacing = (irradianceBoxMaxBias.xyz - irradianceBoxMinDmax.xyz) / float3(counts);
    uint3 cell = uint3(index % counts.x, (index / counts.x) % counts.y, index / (counts.x * counts.y));
    float4 data = SkyProbeData(SkyProbeIndex(int3(cell) + int3(1, 1, 1)));
    float3 center = irradianceBoxMinDmax.xyz + (float3(cell) + 0.5) * spacing + data.xyz;
    float radius = clamp(0.05 * min(spacing.x, min(spacing.y, spacing.z)), 0.05, 0.2);
    float2 lo = 1.0.xx, hi = -1.0.xx;
    bool crossesEye = false;
    bool inFront = false;
    [unroll] for (int i = 0; i < 8; ++i) {
        float3 side = float3((i & 1) != 0 ? 1 : -1, (i & 2) != 0 ? 1 : -1, (i & 4) != 0 ? 1 : -1);
        float4 clip = mul(viewProjection, float4(center + side * radius, 1));
        crossesEye = crossesEye || clip.w <= 0;
        if (clip.w > 0) { inFront = true; lo = min(lo, clip.xy / clip.w); hi = max(hi, clip.xy / clip.w); }
    }
    if (crossesEye) { lo = -1.0.xx; hi = 1.0.xx; }
    Output output;
    output.ndc = inFront ? lerp(max(lo, -1.0.xx), min(hi, 1.0.xx), corners[vertex]) : 2.0.xx;
    output.centerRadius = float4(center, radius);
    output.index = index;
    output.valid = data.w;
    output.position = DuctLogicalClipToNativeClip(float4(output.ndc, 0, 1));
    return output;
}
