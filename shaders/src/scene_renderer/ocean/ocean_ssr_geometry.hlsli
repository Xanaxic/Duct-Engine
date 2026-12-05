float2 SsrOctEncode(float3 n) {
    n /= dot(abs(n), 1.0.xxx);
    return n.y >= 0 ? n.xz : (1 - abs(n.zx)) * float2(n.x < 0 ? -1 : 1, n.z < 0 ? -1 : 1);
}
float3 SsrOctDecode(float2 o) {
    float3 n = float3(o.x, 1 - abs(o.x) - abs(o.y), o.y);
    n.xz -= float2(n.x < 0 ? -1 : 1, n.z < 0 ? -1 : 1) * max(-n.y, 0);
    return normalize(n);
}
float SsrViewDepth(float z) {
    float4 c = ocean.depthProjection;
    return (z * c.w - c.y) / (z * c.z - c.x);
}
float3 SsrWorld(float2 uv, float z) {
    float4 p = mul(ocean.inverseVp, float4(2 * uv - 1, z, 1));
    return p.xyz / p.w;
}
float3 SsrEye(float2 uv) {
    return normalize(SsrWorld(uv, 0) - SsrWorld(uv, 0.5));
}
