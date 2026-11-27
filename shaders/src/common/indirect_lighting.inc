// Shared GLSL/HLSL semantics. The consumer supplies its vector type and texture operations.
// Irradiance is E (not E/pi); specular radiance has not been multiplied by the receiver BRDF.
struct IndirectLightingSample {
    DUCT_INDIRECT_FLOAT3 irradiance;
    DUCT_INDIRECT_FLOAT3 specularRadiance;
    float coverage;
};

#ifdef DUCT_LOCAL_REFLECTIONS
#include "reflection_probes.inc"
#endif

IndirectLightingSample QueryIndirectLighting(
                                            DUCT_INDIRECT_FLOAT3 worldPosition,
                                            DUCT_INDIRECT_FLOAT3 geometricNormal,
                                            DUCT_INDIRECT_FLOAT3 normal,
                                            DUCT_INDIRECT_FLOAT3 reflection,
                                            DUCT_INDIRECT_FLOAT3 viewDirection,
                                            float roughness, float maxLod, bool available) {
#ifdef DUCT_LOCAL_REFLECTIONS
    available = available && DUCT_PROBE_GLOBAL_AVAILABLE;
#endif
    IndirectLightingSample result;
    result.irradiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.specularRadiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.coverage = available ? 1.0 : 0.0;
    float skyVisibility = 1.0;
    if (IsInsideIrradianceVolume(worldPosition)) {
        IrradianceVolumeSample volume = SampleIrradianceVolume(worldPosition, geometricNormal, normal, viewDirection,
                                                               reflection, roughness);
        result.irradiance = volume.irradiance;
        skyVisibility = volume.skyVisibility;
        result.coverage = 1.0;
    } else if (available) {
        result.irradiance = DUCT_INDIRECT_IRRADIANCE(normal);
    }
    if (available) {
        float lod = clamp(roughness * maxLod, 0.0, maxLod);
        result.specularRadiance = DUCT_INDIRECT_SPECULAR(reflection, lod) * skyVisibility;
    }
#ifdef DUCT_LOCAL_REFLECTIONS
    LocalReflectionWeights weights = SelectLocalReflectionWeights(worldPosition, DUCT_PROBE_MASK,
                                                                   DUCT_PROBE_COUNT);
    if (weights.firstWeight > 0.0 || weights.secondWeight > 0.0) {
        result.specularRadiance *= weights.globalWeight;
        if (weights.firstWeight > 0.0) {
            int slot = weights.first;
            result.specularRadiance += weights.firstWeight * DUCT_PROBE_SAMPLE(slot,
                ReflectionParallaxDirection(worldPosition, reflection, slot),
                roughness * DUCT_PROBE_MAX(slot).w);
        }
        if (weights.secondWeight > 0.0) {
            int slot = weights.second;
            result.specularRadiance += weights.secondWeight * DUCT_PROBE_SAMPLE(slot,
                ReflectionParallaxDirection(worldPosition, reflection, slot),
                roughness * DUCT_PROBE_MAX(slot).w);
        }
    }
#endif
    return result;
}

#ifdef DUCT_LIGHTMAP
bool HasBakedLightmapSurface(float coverage) {
    return coverage > 1e-3;
}

DUCT_INDIRECT_FLOAT3 EvaluateBakedLightmapDiffuse(
    DUCT_INDIRECT_FLOAT3 L0, DUCT_INDIRECT_FLOAT3 L1, float coverage, DUCT_INDIRECT_FLOAT3 geometricNormal,
    DUCT_INDIRECT_FLOAT3 normal, DUCT_INDIRECT_FLOAT3 kD, DUCT_INDIRECT_FLOAT3 albedo,
    float pi) {
    // Unowned gutter taps contribute zero to both planes and to coverage.
    float invCoverage = 1.0 / coverage;
    DUCT_INDIRECT_FLOAT3 decodedL1 = L1 * invCoverage;
    float s = min(length(decodedL1), 1.0);
    float gain = 1.0;
    if (s > 0.0) {
        DUCT_INDIRECT_FLOAT3 D = normalize(decodedL1);
        float c0 = max(dot(geometricNormal, D), 0.0);
        float c1 = max(dot(normal, D), 0.0);
        gain = clamp(1.0 + s * (c1 - c0) / max(c0, 0.25), 0.0, 4.0);
    }
    return kD * (L0 * invCoverage) * gain * albedo / pi;
}
#endif

// Values match render::IndirectLightingView. AO affects indirect lighting only.
DUCT_INDIRECT_FLOAT3 ApplyScreenSpaceOcclusion(DUCT_INDIRECT_FLOAT3 diffuse,
                                             DUCT_INDIRECT_FLOAT3 specular,
                                             DUCT_INDIRECT_FLOAT3 albedo, float visibility,
                                             float nDotV, float roughness) {
    DUCT_INDIRECT_FLOAT3 rho = clamp(albedo, 0.0, 1.0);
    DUCT_INDIRECT_FLOAT3 a = 2.0404 * rho - 0.3324;
    DUCT_INDIRECT_FLOAT3 b = -4.7951 * rho + 0.6417;
    DUCT_INDIRECT_FLOAT3 c = 2.7552 * rho + 0.6903;
    DUCT_INDIRECT_FLOAT3 v = DUCT_INDIRECT_FLOAT3(visibility, visibility, visibility);
    DUCT_INDIRECT_FLOAT3 diffuseAO = clamp(max(v, ((visibility * a + b) * visibility + c) *
                                                   visibility), 0.0, 1.0);
    float alphaRoughness = roughness * roughness;
    float specularAO = clamp(pow(nDotV + visibility, exp2(-16.0 * alphaRoughness - 1.0)) -
                                 1.0 + visibility, 0.0, 1.0);
    return diffuse * diffuseAO + specular * specularAO;
}

DUCT_INDIRECT_FLOAT3 ComposeIndirectLighting(DUCT_INDIRECT_FLOAT3 ambient, float occlusion,
                                           float aoOnly,
                                           DUCT_INDIRECT_FLOAT3 direct,
                                           DUCT_INDIRECT_FLOAT3 emissive, uint view) {
#ifdef DUCT_INDIRECT_DEBUG
    if (view == 3u) {
        return DUCT_INDIRECT_FLOAT3(aoOnly, aoOnly, aoOnly);
    }
    float indirectOcclusion = view == 1u ? 0.0 : occlusion;
    float directWeight = view == 2u ? 0.0 : 1.0;
    return ambient * indirectOcclusion + direct * directWeight + emissive;
#else
    return ambient * occlusion + direct + emissive;
#endif
}

#undef DUCT_INDIRECT_FLOAT3
#undef DUCT_INDIRECT_IRRADIANCE
#undef DUCT_INDIRECT_SPECULAR
