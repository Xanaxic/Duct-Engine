#version 450

// Material uniform buffer (set=1, binding=0)
layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 baseColorFactor;
} material;

// Albedo texture sampler (set=1, binding=1)
layout(set = 1, binding = 1) uniform sampler2D albedoTexture;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 texColor = texture(albedoTexture, vUV);
    outColor = texColor * material.baseColorFactor;
}
