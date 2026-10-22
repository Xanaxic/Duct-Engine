// E is irradiance, not outgoing radiance. The consumer owns atlas bindings and vector spelling.
#define DUCT_OCT_INLINE
#define DUCT_OCT_PACK IrradianceOctEncode
#define DUCT_OCT_UNPACK IrradianceOctDecode
#define DUCT_OCT_FLOAT2 DUCT_GI_FLOAT2
#define DUCT_OCT_FLOAT3 DUCT_GI_FLOAT3
#define DUCT_OCT_NORMALIZE normalize
#define DUCT_OCT_ABS abs
#define DUCT_OCT_EPSILON 0.000001F
#include "../../engine/core/math/octahedral.inc"
#undef DUCT_OCT_INLINE
#undef DUCT_OCT_PACK
#undef DUCT_OCT_UNPACK
#undef DUCT_OCT_FLOAT2
#undef DUCT_OCT_FLOAT3
#undef DUCT_OCT_NORMALIZE
#undef DUCT_OCT_ABS
#undef DUCT_OCT_EPSILON

bool IsInsideIrradianceVolume(DUCT_GI_FLOAT3 p) {
    return DUCT_GI_COUNTS.x > 0u && DUCT_GI_INSIDE(p);
}

DUCT_GI_FLOAT3 SampleIrradianceVolume(DUCT_GI_FLOAT3 p, DUCT_GI_FLOAT3 normal,
                                     DUCT_GI_FLOAT3 viewDirection) {
    DUCT_GI_INT3 counts = DUCT_GI_INT3(DUCT_GI_COUNTS.xyz);
    DUCT_GI_FLOAT3 spacing = (DUCT_GI_MAX.xyz - DUCT_GI_MIN.xyz) /
                            DUCT_GI_FLOAT3(counts - DUCT_GI_INT3(1, 1, 1));
    DUCT_GI_FLOAT3 coordinate = clamp((p - DUCT_GI_MIN.xyz) / spacing,
        DUCT_GI_FLOAT3(0, 0, 0), DUCT_GI_FLOAT3(counts - DUCT_GI_INT3(1, 1, 1)));
    DUCT_GI_INT3 base = min(DUCT_GI_INT3(floor(coordinate)), counts - DUCT_GI_INT3(2, 2, 2));
    DUCT_GI_FLOAT3 fraction = coordinate - DUCT_GI_FLOAT3(base);
    DUCT_GI_FLOAT3 biased = p + (normal + viewDirection) * DUCT_GI_MAX.w;
    DUCT_GI_FLOAT2 normalUv = IrradianceOctEncode(normal);
    DUCT_GI_FLOAT3 energy = DUCT_GI_FLOAT3(0, 0, 0);
    float sum = 0;
    int columns = int(DUCT_GI_COUNTS.w);
    int rows = (counts.x * counts.y * counts.z + columns - 1) / columns;
    for (int z = 0; z < 2; ++z)
    for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 2; ++x) {
        DUCT_GI_INT3 cell = base + DUCT_GI_INT3(x, y, z);
        int index = cell.x + counts.x * (cell.y + counts.y * cell.z);
        DUCT_GI_FLOAT2 tile = DUCT_GI_FLOAT2(index % columns, index / columns);
        DUCT_GI_FLOAT2 dimensions = DUCT_GI_FLOAT2(columns, rows);
        DUCT_GI_FLOAT2 eUv = (tile * 8.0 + 1.0 + normalUv * 6.0) / (dimensions * 8.0);
        DUCT_GI_FLOAT4 e = DUCT_GI_E(eUv);
        if (e.a == 0) continue;
        DUCT_GI_FLOAT3 probe = DUCT_GI_MIN.xyz + DUCT_GI_FLOAT3(cell) * spacing;
        DUCT_GI_FLOAT3 delta = biased - probe;
        float distance = length(delta);
        DUCT_GI_FLOAT3 direction = distance > 0 ? delta / distance : normal;
        DUCT_GI_FLOAT2 dUv = (tile * 16.0 + 1.0 + IrradianceOctEncode(direction) * 14.0) /
                             (dimensions * 16.0);
        DUCT_GI_FLOAT2 moments = DUCT_GI_M(dUv);
        float d = min(distance / DUCT_GI_MIN.w, 1.0);
        float visibility = 1;
        if (d > moments.x) {
            float variance = max(moments.y - moments.x * moments.x, 0.0);
            float gap = d - moments.x;
            visibility = variance / (variance + gap * gap);
        }
        DUCT_GI_FLOAT3 towardProbe = probe - p;
        float probeDistance = length(towardProbe);
        float normalWeight = probeDistance > 0 ? max(dot(normal, towardProbe / probeDistance), 0.0) : 1.0;
        float weight = (x == 0 ? 1.0 - fraction.x : fraction.x) *
                       (y == 0 ? 1.0 - fraction.y : fraction.y) *
                       (z == 0 ? 1.0 - fraction.z : fraction.z) * normalWeight * visibility;
        energy += e.rgb * weight;
        sum += weight;
    }
    return sum > 0 ? energy / sum : DUCT_GI_FLOAT3(0, 0, 0);
}
