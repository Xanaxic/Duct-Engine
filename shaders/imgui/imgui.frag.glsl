#version 450

// Dear ImGui fragment shader for the Duct self-written RHI backend.
// Samples the font/texture atlas and modulates by the per-vertex color.
// Standard alpha blending is configured on the pipeline (ColorBlendState::AlphaBlend).

layout(set = 0, binding = 0) uniform sampler2D uTexture;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = vColor * texture(uTexture, vUV);
}
