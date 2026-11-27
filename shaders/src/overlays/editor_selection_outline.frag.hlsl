Texture2D sceneDepthTexture : register(t0, space0);
SamplerState sceneDepthSampler : register(s0, space0);
Texture2D selectionDepthTexture : register(t1, space0);
SamplerState selectionDepthSampler : register(s1, space0);
Texture2D selectionClassTexture : register(t2, space0);
SamplerState selectionClassSampler : register(s2, space0);

cbuffer SelectionOutlinePushConstants : register(b0, space1) {
    float4 visibleColor;
    float4 occludedColor;
    float4 viewportAndDepth;
    float4 sceneDepthJitter;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    const float centerSelectionClass =
        selectionClassTexture.Sample(selectionClassSampler, input.uv).r;
    if (centerSelectionClass >= 0.5) {
        discard;
    }

    const float2 offsets[4] = {
        float2(-1.0, 0.0),
        float2(1.0, 0.0),
        float2(0.0, -1.0),
        float2(0.0, 1.0),
    };
    const float2 visibleTexel = viewportAndDepth.xy * viewportAndDepth.z;
    for (int index = 0; index < 4; ++index) {
        const float2 sampleUv = input.uv + offsets[index] * visibleTexel;
        if (selectionClassTexture.Sample(selectionClassSampler, sampleUv).r >= 0.5 &&
            selectionDepthTexture.Sample(selectionDepthSampler, sampleUv).r <=
                sceneDepthTexture.Sample(sceneDepthSampler, saturate(sampleUv + sceneDepthJitter.xy)).r + viewportAndDepth.w) {
            return visibleColor;
        }
    }

    const float occludedThickness = max(1.0, viewportAndDepth.z * 0.5);
    const float2 occludedTexel = viewportAndDepth.xy * occludedThickness;
    for (int index = 0; index < 4; ++index) {
        const float2 sampleUv = input.uv + offsets[index] * occludedTexel;
        if (selectionClassTexture.Sample(selectionClassSampler, sampleUv).r >= 0.5 &&
            selectionDepthTexture.Sample(selectionDepthSampler, sampleUv).r >
                sceneDepthTexture.Sample(sceneDepthSampler, saturate(sampleUv + sceneDepthJitter.xy)).r + viewportAndDepth.w) {
            return occludedColor;
        }
    }

    discard;
    return float4(0.0, 0.0, 0.0, 0.0);
}
