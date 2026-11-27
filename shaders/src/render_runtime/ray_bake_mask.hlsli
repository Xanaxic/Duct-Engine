#ifdef __spirv__
[[vk::binding(3, 0)]]
#endif
StructuredBuffer<uint> maskAlpha : register(t3, space0);

// Reduce the coordinate before going to integer texels; address each filter tap separately.
float MaskWrapUv(float u, uint wrap) {
    if (wrap == DUCT_RAY_MASK_WRAP_CLAMP) return saturate(u);
    if (wrap == DUCT_RAY_MASK_WRAP_MIRROR) return 1.0 - abs(2.0 * frac(0.5 * u) - 1.0);
    return frac(u);
}

uint MaskAddress(int texel, int size, uint wrap) {
    if (wrap != 0) return uint(clamp(texel, 0, size - 1));
    // Normalized UV and a one-texel footprint only cross one edge.
    return uint(texel < 0 ? texel + size : (texel >= size ? texel - size : texel));
}

float MaskTexel(uint offset, uint2 size, int2 texel, uint2 wrap) {
    const uint index = offset + MaskAddress(texel.x, int(size.x), wrap.x) +
                       MaskAddress(texel.y, int(size.y), wrap.y) * size.x;
    return float((maskAlpha[index >> 2] >> (8u * (index & 3u))) & 255u) / 255.0;
}

bool EvaluateMaskCoverage(uint material, uint corners, float3 barycentrics) {
    const uint cornerBase = sceneData[3].w + corners;
    const float3 a = asfloat(sceneData[cornerBase].xyz);
    const float3 b = asfloat(sceneData[cornerBase + 1].xyz);
    const float3 c = asfloat(sceneData[cornerBase + 2].xyz);
    const float3 sample = a + barycentrics.y * (b - a) + barycentrics.z * (c - a);
    const uint mask = sceneData[sceneData[1].x + 2u * material + 1u].w;
    const float4 rowU = asfloat(sceneData[mask]), rowV = asfloat(sceneData[mask + 1]);
    const uint4 plane = sceneData[mask + 2]; // byte offset, width, height, sampling flags
    float alpha = 1.0;
    if (plane.y != 0) {
        const uint2 wrap = uint2(plane.w & 3u, (plane.w >> 2) & 3u);
        const float3 st = float3(sample.xy, 1.0);
        const float2 uv = float2(MaskWrapUv(dot(rowU.xyz, st), wrap.x),
                                 MaskWrapUv(dot(rowV.xyz, st), wrap.y));
        const float2 p = uv * float2(plane.yz);
        if ((plane.w & DUCT_RAY_MASK_LINEAR_BIT) == 0) {
            alpha = MaskTexel(plane.x, plane.yz, int2(floor(p)), wrap);
        } else {
            const float2 center = p - 0.5;
            const int2 base = int2(floor(center));
            const float2 t = frac(center);
            const float lo = lerp(MaskTexel(plane.x, plane.yz, base, wrap),
                                  MaskTexel(plane.x, plane.yz, base + int2(1, 0), wrap), t.x);
            const float hi = lerp(MaskTexel(plane.x, plane.yz, base + int2(0, 1), wrap),
                                  MaskTexel(plane.x, plane.yz, base + 1, wrap), t.x);
            alpha = lerp(lo, hi, t.y);
        }
    }
    return !(alpha * rowU.w * sample.z < rowV.w);
}
