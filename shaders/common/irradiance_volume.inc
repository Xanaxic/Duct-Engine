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
#ifdef DUCT_GI_SELECT
    return DUCT_GI_SELECT(p);
#else
    return DUCT_GI_COUNTS.x > 0u && DUCT_GI_INSIDE(p);
#endif
}

struct IrradianceVolumeSample {
    DUCT_GI_FLOAT3 irradiance;
    float skyVisibility;
};

int SkyProbeIndex(DUCT_GI_INT3 cell) {
    DUCT_GI_INT3 counts = DUCT_GI_INT3(DUCT_GI_COUNTS.xyz) + DUCT_GI_INT3(2, 2, 2);
    return cell.x + counts.x * (cell.y + counts.y * cell.z);
}

DUCT_GI_FLOAT4 SkyProbeData(int index) {
    int columns = int(DUCT_GI_GEOMETRY.x);
    return DUCT_GI_P(index % columns, index / columns);
}

DUCT_GI_FLOAT2 GeometryTileOrigin(int index) {
    int columns = int(DUCT_GI_GEOMETRY.x);
    return DUCT_GI_FLOAT2(index % columns, index / columns) * DUCT_GI_FLOAT2(16, 24);
}

float SampleProbeSkyVisibility(int index, DUCT_GI_FLOAT2 uv, float roughness) {
    DUCT_GI_FLOAT2 dimensions = DUCT_GI_FLOAT2(DUCT_GI_GEOMETRY.xy) * DUCT_GI_FLOAT2(16, 24);
    DUCT_GI_FLOAT2 pixel = GeometryTileOrigin(index) + DUCT_GI_FLOAT2(1, 17) + uv * 6.0;
    DUCT_GI_FLOAT2 low = DUCT_GI_G(pixel / dimensions);
    DUCT_GI_FLOAT2 high = DUCT_GI_G((pixel + DUCT_GI_FLOAT2(8, 0)) / dimensions);
    float level = clamp(roughness, 0.0, 1.0) * 3.0;
    if (level < 1.0) return low.x + (low.y - low.x) * level;
    if (level < 2.0) return low.y + (high.x - low.y) * (level - 1.0);
    return high.x + (high.y - high.x) * (level - 2.0);
}

DUCT_GI_FLOAT2 IrradianceProbeWeight(DUCT_GI_FLOAT3 p, DUCT_GI_FLOAT3 q, DUCT_GI_FLOAT3 Ng,
                                    DUCT_GI_FLOAT3 probe, int index) {
    DUCT_GI_FLOAT3 v = probe - p;
    float side = dot(Ng, v);
    if (side < 0.0) return DUCT_GI_FLOAT2(0.0, 0.0);
    float r = length(v);
    float c = r > 0.0 ? clamp(side / r, 0.0, 1.0) : 1.0;
    float a = 0.5 + 0.5 * c;
    a *= a;

    DUCT_GI_FLOAT3 delta = q - probe;
    float distance = length(delta);
    DUCT_GI_FLOAT3 direction = distance > 0 ? delta / distance : Ng;
    DUCT_GI_FLOAT2 dimensions = DUCT_GI_FLOAT2(DUCT_GI_GEOMETRY.xy) * DUCT_GI_FLOAT2(16, 24);
    DUCT_GI_FLOAT2 uv = (GeometryTileOrigin(index) + 1.0 +
                        IrradianceOctEncode(direction) * 14.0) / dimensions;
    DUCT_GI_FLOAT2 moments = DUCT_GI_G(uv);
    float gap = max(min(distance / DUCT_GI_MIN.w, 1.0) - moments.x, 0.0);
    float variance = max(moments.y - moments.x * moments.x, 0.0);
    float probability = 1.0;
    if (gap > 0.0)
        probability = variance > 0.0 ? variance / (variance + gap * gap) : 0.0;
    float weight = a * probability * probability * probability;
    float crush = min(weight / 0.2, 1.0);
    return DUCT_GI_FLOAT2(weight * crush * crush, a);
}

float SampleSkyVisibility(DUCT_GI_FLOAT3 p, DUCT_GI_FLOAT3 q, DUCT_GI_FLOAT3 normal,
                           DUCT_GI_FLOAT3 reflection,
                           float roughness, DUCT_GI_FLOAT3 spacing) {
    DUCT_GI_INT3 counts = DUCT_GI_INT3(DUCT_GI_COUNTS.xyz) + DUCT_GI_INT3(2, 2, 2);
    DUCT_GI_FLOAT2 uv = IrradianceOctEncode(reflection);
    for (int attempt = 0; attempt < 2; ++attempt) {
        DUCT_GI_FLOAT3 coordinate = clamp((q - DUCT_GI_MIN.xyz) / spacing + 0.5,
            DUCT_GI_FLOAT3(0, 0, 0), DUCT_GI_FLOAT3(counts - DUCT_GI_INT3(1, 1, 1)));
        DUCT_GI_INT3 base = min(DUCT_GI_INT3(floor(coordinate)), counts - DUCT_GI_INT3(2, 2, 2));
        DUCT_GI_FLOAT3 fraction = coordinate - DUCT_GI_FLOAT3(base);
        float visibility = 0.0;
        DUCT_GI_FLOAT2 sum = DUCT_GI_FLOAT2(0.0, 0.0);
        for (int z = 0; z < 2; ++z)
        for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            DUCT_GI_INT3 cell = base + DUCT_GI_INT3(x, y, z);
            int index = SkyProbeIndex(cell);
            DUCT_GI_FLOAT4 data = SkyProbeData(index);
            if (data.w == 0) continue;
            DUCT_GI_FLOAT3 probe = DUCT_GI_MIN.xyz + (DUCT_GI_FLOAT3(cell) - 0.5) * spacing + data.xyz;
            DUCT_GI_FLOAT2 weights = IrradianceProbeWeight(p, q, normal, probe, index);
            weights *= (x == 0 ? 1.0 - fraction.x : fraction.x) *
                       (y == 0 ? 1.0 - fraction.y : fraction.y) *
                       (z == 0 ? 1.0 - fraction.z : fraction.z);
            visibility += SampleProbeSkyVisibility(index, uv, roughness) * weights.x;
            sum += weights;
        }
        if (sum.y > 0.0)
            return clamp(visibility / max(sum.x, 0.2 * sum.y), 0.0, 1.0);
        if (q.x == p.x && q.y == p.y && q.z == p.z) break;
        q = p;
    }
    return 0.0;
}

IrradianceVolumeSample SampleIrradianceVolume(DUCT_GI_FLOAT3 p, DUCT_GI_FLOAT3 geometricNormal,
                                              DUCT_GI_FLOAT3 normal,
                                              DUCT_GI_FLOAT3 viewDirection,
                                              DUCT_GI_FLOAT3 reflection, float roughness,
                                              bool sampleSkyVisibility) {
    DUCT_GI_INT3 counts = DUCT_GI_INT3(DUCT_GI_COUNTS.xyz);
    DUCT_GI_FLOAT3 q = p + geometricNormal * DUCT_GI_MAX.w + viewDirection * DUCT_GI_VIEW_BIAS;
    DUCT_GI_FLOAT3 spacing = (DUCT_GI_MAX.xyz - DUCT_GI_MIN.xyz) / DUCT_GI_FLOAT3(counts);
    DUCT_GI_FLOAT2 normalUv = IrradianceOctEncode(normal);
    int columns = int(DUCT_GI_COUNTS.w);
    int rows = (counts.x * counts.y * counts.z + columns - 1) / columns;
    IrradianceVolumeSample result;
    result.irradiance = DUCT_GI_FLOAT3(0, 0, 0);
    DUCT_GI_FLOAT3 samplePosition = q;
    for (int attempt = 0; attempt < 2; ++attempt) {
        DUCT_GI_FLOAT3 coordinate = clamp((samplePosition - DUCT_GI_MIN.xyz) / spacing - 0.5,
            DUCT_GI_FLOAT3(0, 0, 0), DUCT_GI_FLOAT3(counts - DUCT_GI_INT3(1, 1, 1)));
        DUCT_GI_INT3 base = min(DUCT_GI_INT3(floor(coordinate)),
            max(counts - DUCT_GI_INT3(2, 2, 2), DUCT_GI_INT3(0, 0, 0)));
        DUCT_GI_FLOAT3 fraction = coordinate - DUCT_GI_FLOAT3(base);
        DUCT_GI_FLOAT3 energy = DUCT_GI_FLOAT3(0, 0, 0);
        DUCT_GI_FLOAT2 sum = DUCT_GI_FLOAT2(0.0, 0.0);
        for (int z = 0; z < 2; ++z)
        for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            DUCT_GI_INT3 cell = base + DUCT_GI_INT3(x, y, z);
            if (cell.x >= counts.x || cell.y >= counts.y || cell.z >= counts.z) continue;
            int index = cell.x + counts.x * (cell.y + counts.y * cell.z);
            int skyIndex = SkyProbeIndex(cell + DUCT_GI_INT3(1, 1, 1));
            DUCT_GI_FLOAT4 data = SkyProbeData(skyIndex);
            if (data.w == 0) continue;
            DUCT_GI_FLOAT2 tile = DUCT_GI_FLOAT2(index % columns, index / columns);
            DUCT_GI_FLOAT2 dimensions = DUCT_GI_FLOAT2(columns, rows);
            DUCT_GI_FLOAT2 eUv = (tile * 8.0 + 1.0 + normalUv * 6.0) / (dimensions * 8.0);
            DUCT_GI_FLOAT3 probe = DUCT_GI_MIN.xyz + (DUCT_GI_FLOAT3(cell) + 0.5) * spacing + data.xyz;
            DUCT_GI_FLOAT2 weights = IrradianceProbeWeight(p, samplePosition, geometricNormal, probe, skyIndex);
            weights *= (x == 0 ? 1.0 - fraction.x : fraction.x) *
                       (y == 0 ? 1.0 - fraction.y : fraction.y) *
                       (z == 0 ? 1.0 - fraction.z : fraction.z);
            energy += DUCT_GI_E(eUv).rgb * weights.x;
            sum += weights;
        }
        if (sum.y > 0.0) {
            result.irradiance = energy / max(sum.x, 0.2 * sum.y);
            break;
        }
        if (samplePosition.x == p.x && samplePosition.y == p.y && samplePosition.z == p.z) break;
        samplePosition = p;
    }
    result.skyVisibility = sampleSkyVisibility
        ? SampleSkyVisibility(p, q, geometricNormal, reflection, roughness, spacing) : 0.0;
    return result;
}
