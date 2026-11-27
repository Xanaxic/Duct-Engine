#include "scene_motion.hlsli"

struct MotionCameraUniforms {
    float4x4 currInvRenderViewProjection;
    float4x4 prevUnjitteredViewProjection;
    uint4 extentFlags;
    float4 currJitterUv;
    float4 cameraDelta;
};
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<MotionCameraUniforms> motionCamera : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState depthSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rg16f")]]
#endif
RWTexture2D<float2> sceneMotion : register(u2, space0);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (any(pixel >= motionCamera.extentFlags.xy))
        return;
    float2 velocity = 0.0;
    if (motionCamera.extentFlags.z != 0u) {
        const float2 currUv = (float2(pixel) + 0.5) / float2(motionCamera.extentFlags.xy);
        const float depth = sceneDepth.Load(int3(pixel, 0));
        const bool sky = depth >= 1.0;
        if (sky && motionCamera.extentFlags.w != 0u) {
            // No change in orientation or projection: avoid round-trip error on a stationary ray.
            sceneMotion[pixel] = 0.0;
            return;
        }
        const float4 worldH = mul(motionCamera.currInvRenderViewProjection,
                                  float4(currUv * 2.0 - 1.0, depth, 1.0));
        if (all(isfinite(worldH)) && abs(worldH.w) > 1e-6) {
            const float3 worldPos = worldH.xyz / worldH.w;
            const float3 prevWorldPos = sky ? worldPos - motionCamera.cameraDelta.xyz : worldPos;
            const float4 prevClip =
                mul(motionCamera.prevUnjitteredViewProjection, float4(prevWorldPos, 1.0));
            velocity = SceneVelocity(currUv - motionCamera.currJitterUv.xy, prevClip);
        }
    }
    sceneMotion[pixel] = velocity;
}
