#include "../../common/duct_d3d12_clip_space.hlsli"
#include "scene_motion_dynamic.hlsli"

struct MotionFrameUniforms {
    float4x4 currRenderVP;
    float4x4 currUnjitteredVP;
    float4x4 prevUnjitteredVP;
};
struct MotionTransform {
    float4x4 currModel;
    float4x4 prevModel;
};
struct MotionDraw { uint transformIndex; uint3 padding; };
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<MotionFrameUniforms> motionFrame : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
StructuredBuffer<MotionTransform> motionTransforms : register(t1, space0);
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<MotionDraw> motionDraw;
#else
ConstantBuffer<MotionDraw> motionDraw : register(b0, space2);
#endif

struct VertexInput {
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 position : POSITION0;
#ifdef DUCT_ALPHA_TEST
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float2 uv0 : TEXCOORD0;
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float2 uv1 : TEXCOORD1;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float4 color : COLOR0;
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    uint materialSelector : TEXCOORD3;
#endif
};

MotionVertex main(VertexInput input) {
    const MotionTransform transform = motionTransforms[motionDraw.transformIndex];
    const float4 local = float4(input.position, 1.0);
#ifdef DUCT_LIGHTMAP
    const float4 world = float4(dot(transform.currModel[0], local),
                                dot(transform.currModel[1], local),
                                dot(transform.currModel[2], local), 1.0);
#else
    const float4 world = mul(transform.currModel, local);
#endif
    const float4 prevWorld = mul(transform.prevModel, local);
    MotionVertex result;
    const float4 logicalClip = mul(motionFrame.currRenderVP, world);
#ifdef __spirv__
    result.position = logicalClip;
#else
    result.position = DuctLogicalClipToD3D12NativeClip(logicalClip);
#endif
    result.currClip = mul(motionFrame.currUnjitteredVP, world);
    result.prevClip = mul(motionFrame.prevUnjitteredVP, prevWorld);
#ifdef DUCT_ALPHA_TEST
    result.uv0 = input.uv0;
    result.uv1 = input.uv1;
    result.alpha = input.color.a;
    result.materialSelector = input.materialSelector;
#endif
    return result;
}
