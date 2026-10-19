// Shared GLSL/HLSL semantics. The consumer supplies its vector type and texture operations.
// Irradiance is E (not E/pi); specular radiance has not been multiplied by the receiver BRDF.
struct IndirectLightingSample {
    DUCT_INDIRECT_FLOAT3 irradiance;
    DUCT_INDIRECT_FLOAT3 specularRadiance;
    float coverage;
    uint source;
};

IndirectLightingSample QueryIndirectLighting(DUCT_INDIRECT_FLOAT3 normal,
                                            DUCT_INDIRECT_FLOAT3 reflection,
                                            float roughness, float maxLod, bool available) {
    const uint kIndirectSourceNone = 0u;
    const uint kIndirectSourceGlobalEnvironment = 1u;
    IndirectLightingSample result;
    result.irradiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.specularRadiance = DUCT_INDIRECT_FLOAT3(0.0, 0.0, 0.0);
    result.coverage = available ? 1.0 : 0.0;
    result.source = available ? kIndirectSourceGlobalEnvironment : kIndirectSourceNone;
    if (available) {
        result.irradiance = DUCT_INDIRECT_IRRADIANCE(normal);
        float lod = clamp(roughness * maxLod, 0.0, maxLod);
        result.specularRadiance = DUCT_INDIRECT_SPECULAR(reflection, lod);
    }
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
