#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D uSceneDepth : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneDepthSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D uSelectionDepth : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState selectionDepthSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D uSelectionClass : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState selectionClassSampler : register(s2, space0);

struct SelectionOutlinePushConstantsData {
    float4 visibleColor;
    float4 occludedColor;
    float4 viewportAndDepth;
    float4 sceneDepthJitter;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<SelectionOutlinePushConstantsData> SelectionOutlinePushConstants;
#else
ConstantBuffer<SelectionOutlinePushConstantsData> SelectionOutlinePushConstants : register(b0, space1);
#endif

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    // These single-mip attachments are sampled after divergent discards.
    const float centerSelectionClass =
        uSelectionClass.SampleLevel(selectionClassSampler, input.uv, 0.0).r;
    if (centerSelectionClass >= 0.5) {
        discard;
    }

    const float2 offsets[4] = {
        float2(-1.0, 0.0),
        float2(1.0, 0.0),
        float2(0.0, -1.0),
        float2(0.0, 1.0),
    };
    const float2 visibleTexel = SelectionOutlinePushConstants.viewportAndDepth.xy * SelectionOutlinePushConstants.viewportAndDepth.z;
    for (int index = 0; index < 4; ++index) {
        const float2 sampleUv = input.uv + offsets[index] * visibleTexel;
        if (uSelectionClass.SampleLevel(selectionClassSampler, sampleUv, 0.0).r >= 0.5 &&
            uSelectionDepth.SampleLevel(selectionDepthSampler, sampleUv, 0.0).r <=
                uSceneDepth.SampleLevel(sceneDepthSampler, saturate(sampleUv + SelectionOutlinePushConstants.sceneDepthJitter.xy), 0.0).r + SelectionOutlinePushConstants.viewportAndDepth.w) {
            return SelectionOutlinePushConstants.visibleColor;
        }
    }

    const float occludedThickness = max(1.0, SelectionOutlinePushConstants.viewportAndDepth.z * 0.5);
    const float2 occludedTexel = SelectionOutlinePushConstants.viewportAndDepth.xy * occludedThickness;
    for (int index = 0; index < 4; ++index) {
        const float2 sampleUv = input.uv + offsets[index] * occludedTexel;
        if (uSelectionClass.SampleLevel(selectionClassSampler, sampleUv, 0.0).r >= 0.5 &&
            uSelectionDepth.SampleLevel(selectionDepthSampler, sampleUv, 0.0).r >
                uSceneDepth.SampleLevel(sceneDepthSampler, saturate(sampleUv + SelectionOutlinePushConstants.sceneDepthJitter.xy), 0.0).r + SelectionOutlinePushConstants.viewportAndDepth.w) {
            return SelectionOutlinePushConstants.occludedColor;
        }
    }

    discard;
    return float4(0.0, 0.0, 0.0, 0.0);
}
