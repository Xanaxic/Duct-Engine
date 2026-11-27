// Jimenez 13-tap downsample: four interlocking outer boxes and one inner box.
float3 DownsampleBloom(float2 uv, float2 texelSize) {
    const float3 a = ReadTap(uv + float2(-1.0, -1.0) * texelSize);
    const float3 b = ReadTap(uv + float2( 0.0, -1.0) * texelSize);
    const float3 c = ReadTap(uv + float2( 1.0, -1.0) * texelSize);
    const float3 d = ReadTap(uv + float2(-1.0,  0.0) * texelSize);
    const float3 e = ReadTap(uv);
    const float3 f = ReadTap(uv + float2( 1.0,  0.0) * texelSize);
    const float3 g = ReadTap(uv + float2(-1.0,  1.0) * texelSize);
    const float3 h = ReadTap(uv + float2( 0.0,  1.0) * texelSize);
    const float3 i = ReadTap(uv + float2( 1.0,  1.0) * texelSize);
    const float3 j = ReadTap(uv + float2(-0.5, -0.5) * texelSize);
    const float3 k = ReadTap(uv + float2( 0.5, -0.5) * texelSize);
    const float3 l = ReadTap(uv + float2(-0.5,  0.5) * texelSize);
    const float3 m = ReadTap(uv + float2( 0.5,  0.5) * texelSize);
    const float3 g0 = (a + b + d + e) * 0.25;
    const float3 g1 = (b + c + e + f) * 0.25;
    const float3 g2 = (d + e + g + h) * 0.25;
    const float3 g3 = (e + f + h + i) * 0.25;
    const float3 g4 = (j + k + l + m) * 0.25;
#ifdef BLOOM_PREFILTER
    const float4 w = 0.125 / (1.0 + float4(Luminance(g0), Luminance(g1),
                                            Luminance(g2), Luminance(g3)));
    const float w4 = 0.5 / (1.0 + Luminance(g4));
    return (w.x*g0 + w.y*g1 + w.z*g2 + w.w*g3 + w4*g4) / max(dot(w, 1.0.xxxx) + w4, 1e-5);
#else
    return 0.125 * (g0 + g1 + g2 + g3) + 0.5 * g4;
#endif
}
