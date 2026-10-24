// Shared GLSL/HLSL semantics. The consumer supplies its vector type and texture operations.
// Irradiance is E (not E/pi); specular radiance has not been multiplied by the receiver BRDF.
struct IndirectLightingSample {
    DUCT_INDIRECT_FLOAT3 irradiance;
    DUCT_INDIRECT_FLOAT3 specularRadiance;
    float coverage;
    uint source;
#ifdef DUCT_LOCAL_REFLECTIONS
    uint specularSource;
#endif
};

#ifdef DUCT_LOCAL_REFLECTIONS
#include "reflection_probes.inc"
#endif

IndirectLightingSample QueryIndirectLighting(
                                            DUCT_INDIRECT_FLOAT3 worldPosition,
                                            DUCT_INDIRECT_FLOAT3 normal,
                                            DUCT_INDIRECT_FLOAT3 reflection,
                                            DUCT_INDIRECT_FLOAT3 viewDirection,
                                            float roughness, float maxLod, bool available,
                                            bool captureIrradiance) {
#ifdef DUCT_LOCAL_REFLECTIONS
    available = available && DUCT_PROBE_GLOBAL_AVAILABLE;
#endif
    const uint kIndirectSourceNone = 0u;
    const uint kIndirectSourceGlobalEnvironment = 1u;
    IndirectLightingSample result;
    result.irradiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.specularRadiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.coverage = available ? 1.0 : 0.0;
    result.source = available ? kIndirectSourceGlobalEnvironment : kIndirectSourceNone;
#ifdef DUCT_LOCAL_REFLECTIONS
    result.specularSource = result.source;
#endif
    float skyVisibility = 1.0;
    if (IsInsideIrradianceVolume(worldPosition, normal)) {
        IrradianceVolumeSample volume = SampleIrradianceVolume(worldPosition, normal, viewDirection,
                                                               reflection, roughness, !captureIrradiance);
        result.irradiance = volume.irradiance;
        skyVisibility = volume.skyVisibility;
        result.coverage = 1.0;
    } else if (available) {
        result.irradiance = DUCT_INDIRECT_IRRADIANCE(normal);
    }
    if (captureIrradiance)
        return result;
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
        result.specularSource = weights.globalWeight > 0.0 && available ? 3u : 2u;
    }
#endif
    return result;
}

// Values match render::IndirectLightingView. AO affects indirect lighting only.
DUCT_INDIRECT_FLOAT3 ComposeIndirectLighting(DUCT_INDIRECT_FLOAT3 ambient, float occlusion,
                                           DUCT_INDIRECT_FLOAT3 direct,
                                           DUCT_INDIRECT_FLOAT3 emissive, uint view) {
#ifdef DUCT_INDIRECT_DEBUG
    if (view == 3u) {
        return DUCT_INDIRECT_FLOAT3(occlusion, occlusion, occlusion);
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
