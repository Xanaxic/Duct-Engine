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
struct Input {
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
struct Output {
    float4 color : SV_Target0;
    float depth : SV_Depth;
};
Output main(Input input) {
    irradianceRegion = irradianceCountPreview.y;
    float4 nearH = mul(inverseViewProjection, float4(input.ndc, 0, 1));
    float4 farH = mul(inverseViewProjection, float4(input.ndc, 1, 1));
    float3 origin = nearH.xyz / nearH.w;
    float3 direction = normalize(farH.xyz / farH.w - origin);
    float3 delta = origin - input.centerRadius.xyz;
    float b = dot(delta, direction);
    float d = b * b - dot(delta, delta) + input.centerRadius.w * input.centerRadius.w;
    if (d < 0) discard;
    float t = -b - sqrt(d);
    if (t < 0) t = -b + sqrt(d);
    if (t < 0) discard;
    float3 hit = origin + t * direction;
    float4 clipPosition = mul(viewProjection, float4(hit, 1));
    float depth = clipPosition.z / clipPosition.w;
    if (depth < 0 || depth > 1) discard;
    float3 normal = normalize(hit - input.centerRadius.xyz);
    uint columns = irradianceCountsColumns.w;
    uint count = irradianceCountsColumns.x * irradianceCountsColumns.y * irradianceCountsColumns.z;
    uint rows = (count + columns - 1) / columns;
    float2 tile = float2(input.index % columns, input.index / columns);
    float2 uv = (tile * 8.0 + 1.0 + IrradianceOctEncode(normal) * 6.0) / (float2(columns, rows) * 8.0);
    Output output;
    output.color = float4(input.valid == 0 ? float3(1, 0, 0) : DUCT_GI_E(uv).rgb / 3.14159265359, 1);
    output.depth = depth;
    return output;
}
