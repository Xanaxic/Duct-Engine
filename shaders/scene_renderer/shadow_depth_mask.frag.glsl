#version 450
layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 baseColorFactor;
    vec4 emissiveAndNormalScale;
    vec4 metallicRoughnessPadding;
    vec4 alphaParams;
    vec4 textureUvRows[10];
} material;
layout(set = 1, binding = 1) uniform sampler2D albedoTexture;
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec2 vUV1;
layout(location = 2) in float vAlpha;
void main() {
    vec3 uv = vec3(material.textureUvRows[0].w > 0.5 ? vUV1 : vUV, 1.0);
    vec2 transformed = vec2(dot(material.textureUvRows[0].xyz, uv), dot(material.textureUvRows[1].xyz, uv));
    if (texture(albedoTexture, transformed).a * material.baseColorFactor.a * vAlpha < material.alphaParams.x) discard;
}
