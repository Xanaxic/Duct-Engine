#version 450
#extension GL_GOOGLE_include_directive : require
#include "../shared/material_uniforms.glsli"
layout(set = 1, binding = 1) uniform sampler2D albedoTexture;
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec2 vUV1;
layout(location = 2) in float vAlpha;
layout(location = 3) in float vPlaneDist;
void main() {
    vec3 uv = vec3(material.textureUvRows[0].w > 0.5 ? vUV1 : vUV, 1.0);
    vec2 transformed = vec2(dot(material.textureUvRows[0].xyz, uv), dot(material.textureUvRows[1].xyz, uv));
    float alpha = texture(albedoTexture, transformed).a * material.baseColorFactor.a * vAlpha;
    if (vPlaneDist <= 0.0 || alpha < material.alphaParams.x) discard;
}
