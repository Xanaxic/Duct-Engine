struct CasParameters {
    uint2 extent;
    float sharpness;
    float padding;
};

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<CasParameters> cas : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> resolvedSceneColor : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState pointClamp : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> sharpenedSceneColor : register(u2, space0);

float4 SanitizeHdr(float4 c) {
    const bool4 finite = (asuint(c) & 0x7f800000u) != 0x7f800000u;
    return clamp(select(finite, c, 0.0), 0.0, 65000.0);
}

float Luminance(float3 rgb) {
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

float3 Perceptual(float3 rgb) {
    return rgb / (1.0 + Luminance(rgb));
}

float3 Neighbor(int2 pixel, int2 offset) {
    const int2 q = clamp(pixel + offset, 0, int2(cas.extent) - 1);
    return Perceptual(SanitizeHdr(resolvedSceneColor.Load(int3(q, 0))).rgb);
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (any(pixel >= cas.extent))
        return;
    const int2 q = int2(pixel);
    const float4 center = SanitizeHdr(resolvedSceneColor.Load(int3(q, 0)));
    const float3 e = Perceptual(center.rgb);
    const float3 b = Neighbor(q, int2(0, -1));
    const float3 d = Neighbor(q, int2(-1, 0));
    const float3 f = Neighbor(q, int2(1, 0));
    const float3 h = Neighbor(q, int2(0, 1));
    const float3 mn = min(e, min(min(b, d), min(f, h)));
    const float3 mx = max(e, max(max(b, d), max(f, h)));
    const float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, 1e-4)));
    const float3 w = amp * (-1.0 / lerp(8.0, 5.0, saturate(cas.sharpness)));
    const float3 outP = clamp((e + (b + d + f + h) * w) / (1.0 + 4.0 * w), mn, mx);
    const float3 outHdr = outP / max(1.0 - Luminance(outP), 1e-4);
    sharpenedSceneColor[pixel] = SanitizeHdr(float4(outHdr, center.a));
}
