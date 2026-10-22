// Shared C++/GLSL/HLSL definition. The includer supplies vector types, abs/normalize,
// epsilon, function names and inline/attribute spelling; packing.h is the C++ entry.
DUCT_OCT_INLINE DUCT_OCT_FLOAT2 DUCT_OCT_PACK(DUCT_OCT_FLOAT3 normal) {
    DUCT_OCT_FLOAT3 n = DUCT_OCT_NORMALIZE(normal);
    float absSum = DUCT_OCT_ABS(n.x) + DUCT_OCT_ABS(n.y) + DUCT_OCT_ABS(n.z);
    if (absSum <= DUCT_OCT_EPSILON)
        return DUCT_OCT_FLOAT2(0.5F, 0.5F);
    DUCT_OCT_FLOAT2 oct = DUCT_OCT_FLOAT2(n.x / absSum, n.y / absSum);
    if (n.z < 0.0F) {
        float tx = (1.0F - DUCT_OCT_ABS(oct.y)) * (oct.x >= 0.0F ? 1.0F : -1.0F);
        float ty = (1.0F - DUCT_OCT_ABS(oct.x)) * (oct.y >= 0.0F ? 1.0F : -1.0F);
        oct = DUCT_OCT_FLOAT2(tx, ty);
    }
    return DUCT_OCT_FLOAT2(oct.x * 0.5F + 0.5F, oct.y * 0.5F + 0.5F);
}

DUCT_OCT_INLINE DUCT_OCT_FLOAT3 DUCT_OCT_UNPACK(DUCT_OCT_FLOAT2 packed) {
    DUCT_OCT_FLOAT2 oct = DUCT_OCT_FLOAT2(packed.x * 2.0F - 1.0F, packed.y * 2.0F - 1.0F);
    DUCT_OCT_FLOAT3 n = DUCT_OCT_FLOAT3(oct.x, oct.y, 1.0F - DUCT_OCT_ABS(oct.x) - DUCT_OCT_ABS(oct.y));
    if (n.z < 0.0F) {
        float tx = (1.0F - DUCT_OCT_ABS(oct.y)) * (oct.x >= 0.0F ? 1.0F : -1.0F);
        float ty = (1.0F - DUCT_OCT_ABS(oct.x)) * (oct.y >= 0.0F ? 1.0F : -1.0F);
        n = DUCT_OCT_FLOAT3(tx, ty, n.z);
    }
    return DUCT_OCT_NORMALIZE(n);
}
