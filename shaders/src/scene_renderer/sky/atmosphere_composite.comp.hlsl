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
#define MEDIUM_F4 float4
#define MEDIUM_U4 uint4
#include "../fog/camera_medium_frame.inc"
#undef MEDIUM_F4
#undef MEDIUM_U4
};

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceColor : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceColorSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sourceDepth : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceDepthSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceNormal : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceNormalSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> aerialRadiance : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState aerialRadianceSampler : register(s4, space0);
#ifdef DUCT_FROXEL_MEDIUM
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> integratedFog : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState integratedFogSampler : register(s5, space0);
#else
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> aerialOpticalDepth : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState aerialOpticalDepthSampler : register(s5, space0);
#endif
#ifdef __spirv__
[[vk::binding(6, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> composedColor : register(u6, space0);

#define MEDIUM_F2 float2
#define MEDIUM_F3 float3
#define MEDIUM_F4 float4
#define MEDIUM_FIELD(name) name
#define MEDIUM_UNPROJECT(v) mul(inverseViewProjection, v)
#define MEDIUM_LERP lerp
#define MEDIUM_SAMPLE_L(uv) aerialRadiance.SampleLevel(aerialRadianceSampler, uv, 0).rgb
#ifdef DUCT_FROXEL_MEDIUM
#define MEDIUM_SAMPLE_FOG(uvw) integratedFog.SampleLevel(integratedFogSampler, uvw, 0)
#else
#define MEDIUM_SAMPLE_TAU(uv) aerialOpticalDepth.SampleLevel(aerialOpticalDepthSampler, uv, 0).rgb
#endif
#include "../fog/camera_medium.inc"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size;
    composedColor.GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;
    const float4 source = sourceColor.Load(int3(id.xy, 0));
    const float depth = sourceDepth.Load(int3(id.xy, 0));
    const bool sky = sourceNormal.Load(int3(id.xy, 0)).a < 0.5;
    if (sky && mediumFlags.x == 0u) {
        composedColor[id.xy] = source;
        return;
    }
    const float2 uv = (float2(id.xy) + 0.5) * viewportOriginInvExtent.zw;
    const MediumRay ray = MediumPixelRay(uv);
    const float distance = sky ? ray.farDistance :
        dot(MediumUnproject(uv, depth) - ray.origin, ray.direction);
    const float3 rgb = ApplyCameraMedium(source.rgb, uv, ray, distance, sky);
    composedColor[id.xy] = float4(rgb, source.a);
}
