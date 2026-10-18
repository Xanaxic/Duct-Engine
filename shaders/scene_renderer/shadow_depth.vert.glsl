#version 450
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec2 aUV1;
layout(location = 3) in vec4 aColor;
layout(push_constant) uniform ShadowDepthPush {
    mat4 model;
    mat4 shadowMatrix;
} pushData;
layout(location = 0) out vec2 vUV;
layout(location = 1) out vec2 vUV1;
layout(location = 2) out float vAlpha;
void main() {
    gl_Position = pushData.shadowMatrix * pushData.model * vec4(aPosition, 1.0);
    vUV = aUV;
    vUV1 = aUV1;
    vAlpha = aColor.a;
}
