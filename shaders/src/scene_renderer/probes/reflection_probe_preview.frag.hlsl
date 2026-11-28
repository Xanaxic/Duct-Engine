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
#ifdef __spirv__
[[vk::binding(0, 1), vk::combinedImageSampler]]
#endif
TextureCube reflectionCubemap : register(t0, space1);
#ifdef __spirv__
[[vk::binding(0, 1), vk::combinedImageSampler]]
#endif
SamplerState reflectionCubemapSampler : register(s0, space1);
struct ProbePreviewPushData {
    float4 centerRadius;
    float4 bounds;
    float4 options;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<ProbePreviewPushData> ProbePreviewPush;
#else
ConstantBuffer<ProbePreviewPushData> ProbePreviewPush : register(b0, space2);
#endif
struct Input {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 ndc : TEXCOORD0;
};
struct Output {
    float4 color : SV_Target0;
    float depth : SV_Depth;
};
Output main(Input input) {
    float4 nearH = mul(inverseViewProjection, float4(input.ndc, 0, 1));
    float4 farH = mul(inverseViewProjection, float4(input.ndc, 1, 1));
    float3 origin = nearH.xyz / nearH.w;
    float3 direction = normalize(farH.xyz / farH.w - origin);
    float3 delta = origin - ProbePreviewPush.centerRadius.xyz;
    float b = dot(delta, direction);
    float d = b * b - dot(delta, delta) + ProbePreviewPush.centerRadius.w * ProbePreviewPush.centerRadius.w;
    if (d < 0) discard;
    float t = -b - sqrt(d);
    if (t < 0) t = -b + sqrt(d);
    if (t < 0) discard;
    float3 hit = origin + t * direction;
    float4 clipPosition = mul(viewProjection, float4(hit, 1));
    float depth = clipPosition.z / clipPosition.w;
    if (depth < 0 || depth > 1) discard;
    float3 normal = normalize(hit - ProbePreviewPush.centerRadius.xyz);
    Output output;
    float3 radiance;
    [branch] if (ProbePreviewPush.options.x > 0.5)
        radiance = max(reflectionCubemap.SampleLevel(reflectionCubemapSampler,
            reflect(direction, normal), 0).rgb, 0.0.xxx);
    else {
        // Fixed camera-relative metal shading for the unbaked marker, independent of scene lights.
        float4 rightH = mul(inverseViewProjection, float4(1, 0, 0, 0));
        float4 downH = mul(inverseViewProjection, float4(0, 1, 0, 0));
        float3 right = normalize(rightH.xyz * nearH.w - nearH.xyz * rightH.w);
        float3 up = -normalize(downH.xyz * nearH.w - nearH.xyz * downH.w);
        float3 n = float3(dot(normal, right), dot(normal, up), dot(normal, cross(right, up)));
        float key = 0.72 * exp2(28.5 * (dot(n, float3(0.036, 0.455, 0.890)) - 1.0));
        float top = 0.10 * exp2(18.3 * (dot(n, float3(0.130, 0.889, 0.439)) - 1.0));
        float bounce = 0.15 * exp2(3.54 * (dot(n, float3(0.144, -0.982, 0.123)) - 1.0));
        float edge = 1.0 - max(dot(normal, -direction), 0.0);
        radiance = (0.00005 + key + top + bounce + 0.26 * edge * edge).xxx;
    }
    output.color = float4(radiance, 1);
    output.depth = depth;
    return output;
}
