#version 450

layout(set = 0, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 1) uniform sampler2D uSelectionDepth;
layout(set = 0, binding = 2) uniform sampler2D uSelectionClass;

layout(push_constant) uniform SelectionOutlinePushConstants {
    vec4 visibleColor;
    vec4 occludedColor;
    vec4 viewportAndDepth;
    vec4 sceneDepthJitter;
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    const float centerSelectionClass = texture(uSelectionClass, vUv).r;
    if (centerSelectionClass >= 0.5) {
        discard;
    }

    const vec2 offsets[4] = vec2[](
        vec2(-1.0, 0.0),
        vec2(1.0, 0.0),
        vec2(0.0, -1.0),
        vec2(0.0, 1.0)
    );
    const vec2 visibleTexel = pc.viewportAndDepth.xy * pc.viewportAndDepth.z;
    for (int index = 0; index < 4; ++index) {
        const vec2 sampleUv = vUv + offsets[index] * visibleTexel;
        if (texture(uSelectionClass, sampleUv).r >= 0.5 &&
            texture(uSelectionDepth, sampleUv).r <=
                texture(uSceneDepth, clamp(sampleUv + pc.sceneDepthJitter.xy, 0.0, 1.0)).r + pc.viewportAndDepth.w) {
            outColor = pc.visibleColor;
            return;
        }
    }

    const float occludedThickness = max(1.0, pc.viewportAndDepth.z * 0.5);
    const vec2 occludedTexel = pc.viewportAndDepth.xy * occludedThickness;
    for (int index = 0; index < 4; ++index) {
        const vec2 sampleUv = vUv + offsets[index] * occludedTexel;
        if (texture(uSelectionClass, sampleUv).r >= 0.5 &&
            texture(uSelectionDepth, sampleUv).r >
                texture(uSceneDepth, clamp(sampleUv + pc.sceneDepthJitter.xy, 0.0, 1.0)).r + pc.viewportAndDepth.w) {
            outColor = pc.occludedColor;
            return;
        }
    }

    discard;
}
