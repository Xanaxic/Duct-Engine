#version 450

// Dear ImGui vertex shader for the Duct self-written RHI backend.
//
// Vertex layout matches the backend's repacked ImDrawVert:
//   location 0: position (Float32x2, pixels in ImGui framebuffer space)
//   location 1: uv       (Float32x2)
//   location 2: color    (Float32x4, linear 0..1 — backend converts from ImU32)
//
// The push constant carries the orthographic transform from ImGui pixel space
// to Vulkan clip space (Y-down NDC): clip = pos * scale + translate.
//   scale     = (2/width, 2/height)
//   translate = (-1, -1)

layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aColor;

layout(push_constant) uniform PushConstants {
    vec2 scale;
    vec2 translate;
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

void main() {
    vUV = aUV;
    vColor = aColor;
    gl_Position = vec4(aPosition * pc.scale + pc.translate, 0.0, 1.0);
}
