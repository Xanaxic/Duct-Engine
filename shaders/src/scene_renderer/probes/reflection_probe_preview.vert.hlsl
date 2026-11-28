#include "../../common/duct_d3d12_clip_space.hlsli"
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
struct Output {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 ndc : TEXCOORD0;
};
static const float2 corners[6] = {float2(0,0), float2(1,0), float2(1,1),
                                float2(1,1), float2(0,1), float2(0,0)};
Output main(uint vertex : SV_VertexID) {
    Output output;
    output.ndc = lerp(max(ProbePreviewPush.bounds.xy, -1.0.xx), min(ProbePreviewPush.bounds.zw, 1.0.xx), corners[vertex]);
    output.position = DuctLogicalClipToNativeClip(float4(output.ndc, 0, 1));
    return output;
}
