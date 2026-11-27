#ifdef DUCT_VIEW_NORMAL_HLSL
#define DUCT_VN_F2 float2
#define DUCT_VN_F3 float3
#define DUCT_VN_F4 float4
#define DUCT_VN_U2 uint2
#define DUCT_VN_U4 uint4
#else
#define DUCT_VN_F2 vec2
#define DUCT_VN_F3 vec3
#define DUCT_VN_F4 vec4
#define DUCT_VN_U2 uvec2
#define DUCT_VN_U4 uvec4
#endif

DUCT_VN_F2 SceneNormalSignNZ(DUCT_VN_F2 v) {
    return DUCT_VN_F2(v.x < 0.0 ? -1.0 : 1.0, v.y < 0.0 ? -1.0 : 1.0);
}

DUCT_VN_F4 EncodeSceneViewNormal(DUCT_VN_F3 n) {
    DUCT_VN_F3 p = n / (abs(n.x) + abs(n.y) + abs(n.z));
    DUCT_VN_F2 o = p.z < 0.0 ? (1.0 - abs(p.yx)) * SceneNormalSignNZ(p.xy) : p.xy;
    DUCT_VN_U2 q = DUCT_VN_U2(floor(clamp(o * 0.5 + 0.5, 0.0, 1.0) * 4095.0 + 0.5));
    return DUCT_VN_F4(q.x & 255u, q.y & 255u, (q.x >> 8u) | ((q.y >> 8u) << 4u), 255u)
           / 255.0;
}

// Pass unfiltered RGBA8 values; a clear pixel has no normal.
bool DecodeSceneViewNormal(DUCT_VN_F4 rgba, out DUCT_VN_F3 n) {
    DUCT_VN_U4 b = DUCT_VN_U4(floor(rgba * 255.0 + 0.5));
    if (b.a != 255u) {
        n = DUCT_VN_F3(0.0, 0.0, 0.0);
        return false;
    }
    DUCT_VN_U2 q = DUCT_VN_U2(b.r | ((b.b & 15u) << 8u), b.g | ((b.b >> 4u) << 8u));
    DUCT_VN_F2 o = 2.0 * DUCT_VN_F2(q) / 4095.0 - 1.0;
    DUCT_VN_F3 v = DUCT_VN_F3(o, 1.0 - abs(o.x) - abs(o.y));
    v.xy -= SceneNormalSignNZ(v.xy) * max(-v.z, 0.0);
    n = normalize(v);
    return true;
}

#undef DUCT_VN_F2
#undef DUCT_VN_F3
#undef DUCT_VN_F4
#undef DUCT_VN_U2
#undef DUCT_VN_U4
