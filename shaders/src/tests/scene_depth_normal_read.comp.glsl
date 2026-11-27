#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D inputDepth;
layout(set = 0, binding = 1) uniform sampler2D inputNormal;
layout(set = 0, binding = 2) buffer Pixels { uvec4 pixels[]; };
layout(push_constant) uniform Readback { uvec4 extent; } pc;
void main() {
    uvec2 p = gl_GlobalInvocationID.xy;
    if (any(greaterThanEqual(p, pc.extent.xy))) return;
    ivec2 coords = ivec2(p);
    uvec4 b = pc.extent.z != 0u
        ? uvec4(floor(texelFetch(inputNormal, coords, 0) * 255.0 + 0.5)) : uvec4(0);
    uint packed = b.r | (b.g << 8u) | (b.b << 16u) | (b.a << 24u);
    vec3 value = texelFetch(inputDepth, coords, int(pc.extent.w)).rgb;
    pixels[p.y * pc.extent.x + p.x] = uvec4(floatBitsToUint(value.r), packed,
                                           floatBitsToUint(value.gb));
}
