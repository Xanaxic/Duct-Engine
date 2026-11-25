#ifndef DUCT_PHYSICAL_ATMOSPHERE_SCATTER
#define DUCT_PHYSICAL_ATMOSPHERE_SCATTER

// AtmosLookup and AtmosReadTau/AtmosReadMultiple are supplied by the caller.
#ifdef __cplusplus
namespace duct::scene_renderer::atmosphere {
#define ATM_FN inline
#else
#define ATM_FN
#define AtmosVec float3
#endif

ATM_FN AtmosVec AtmosTransmittance(AtmosLookup lookup, float h, float mu) {
    h = clamp(h, 0.0F, kAtmosphereKm);
    if (mu < AtmosHorizon(h))
        return AtmosVec(0.0F, 0.0F, 0.0F);
    return AtmosExpNegative(AtmosReadTau(lookup, AtmosTauX(h, mu), AtmosTauY(h)));
}

ATM_FN AtmosVec AtmosIncidentSource(AtmosLookup lookup, AtmosCoefficients m, float height,
                                    float sunMu, float phaseR, float phaseM, bool includeMultiple) {
    AtmosVec source = AtmosProduct(AtmosTransmittance(lookup, height, sunMu),
                                   m.rayleigh * phaseR + m.mie * phaseM);
    if (includeMultiple)
        source += AtmosProduct(m.rayleigh + m.mie,
                               AtmosReadMultiple(lookup, clamp(sunMu * 0.5F + 0.5F, 0.0F, 1.0F),
                                                 clamp(height / kAtmosphereKm, 0.0F, 1.0F)));
    return source;
}

struct AtmosIntegral {
    AtmosVec light;
    AtmosVec feedback;
};

ATM_FN AtmosIntegral AtmosIntegrate(AtmosMedium medium, AtmosLookup lookup, float h, AtmosVec ray,
                                    AtmosVec sun, int steps, bool estimateMultiple) {
    AtmosIntegral result;
    result.light = AtmosVec(0.0F, 0.0F, 0.0F);
    result.feedback = AtmosVec(0.0F, 0.0F, 0.0F);
    const AtmosPath path = AtmosIntersect(h, ray.y);
    if (path.end <= path.start && !path.ground)
        return result;
    const float r = kGroundKm + h;
    const float viewSun = clamp(AtmosDot(ray, sun), -1.0F, 1.0F);
    const float rayleighPhase =
        estimateMultiple ? 1.0F / (4.0F * kAtmospherePi) : AtmosRayleighPhase(viewSun);
    const float miePhase =
        estimateMultiple ? 1.0F / (4.0F * kAtmospherePi) : AtmosMiePhase(viewSun);
    AtmosVec transmission = AtmosVec(1.0F, 1.0F, 1.0F);
    float left = path.start;
    for (int i = 1; i <= steps; ++i) {
        const float fraction = float(i) / float(steps);
        // A descending ray benefits from smaller segments at its ground endpoint.
        const float f =
            h > 20.0F && ray.y < 0.0F ? fraction * (2.0F - fraction) : fraction * fraction;
        const float right = path.start + (path.end - path.start) * f;
        const float d = (left + right) * 0.5F;
        const float height = AtmosHeightAt(h, ray.y, d);
        const float sunMu = (r * sun.y + d * viewSun) / (kGroundKm + height);
        const AtmosCoefficients scatter = AtmosDensity(medium, height);
        const AtmosVec scatterSum = scatter.rayleigh + scatter.mie;
        const AtmosVec weight = AtmosSegmentWeight(transmission, scatter.extinction, right - left);
        const AtmosVec source = AtmosIncidentSource(lookup, scatter, height, sunMu, rayleighPhase,
                                                    miePhase, !estimateMultiple);
        if (estimateMultiple)
            result.feedback += AtmosProduct(scatterSum, weight);
        result.light += AtmosProduct(source, weight);
        transmission =
            AtmosProduct(transmission, AtmosExpNegative(scatter.extinction * (right - left)));
        left = right;
    }
    if (path.ground) {
        const float groundSunMu = (r * sun.y + path.end * viewSun) / kGroundKm;
        const AtmosVec solar = AtmosTransmittance(lookup, 0.0F, groundSunMu) *
                               (max(groundSunMu, 0.0F) / kAtmospherePi);
        result.light += AtmosProduct(AtmosProduct(solar, medium.groundAlbedo), transmission);
    }
    return result;
}

ATM_FN AtmosVec AtmosMultipleDirection(int index) {
    const float y = 1.0F - 2.0F * (float(index) + 0.5F) / 64.0F;
    const float phi = float(index) * 2.39996323F;
    const float width = sqrt(max(0.0F, 1.0F - y * y));
    return AtmosVec(cos(phi) * width, y, sin(phi) * width);
}

ATM_FN AtmosVec AtmosMultipleScattering(AtmosMedium medium, AtmosLookup lookup, float h,
                                        float sunMu) {
    const AtmosVec sun = AtmosVec(sqrt(max(0.0F, 1.0F - sunMu * sunMu)), sunMu, 0.0F);
    AtmosVec light = AtmosVec(0.0F, 0.0F, 0.0F);
    AtmosVec feedback = AtmosVec(0.0F, 0.0F, 0.0F);
    for (int i = 0; i < 64; ++i) {
        const AtmosIntegral integral =
            AtmosIntegrate(medium, lookup, h, AtmosMultipleDirection(i), sun, 24, true);
        light += integral.light;
        feedback += integral.feedback;
    }
    return AtmosVec(light.x / max(64.0F - feedback.x, 0.064F),
                    light.y / max(64.0F - feedback.y, 0.064F),
                    light.z / max(64.0F - feedback.z, 0.064F));
}

#ifdef __cplusplus
} // namespace duct::scene_renderer::atmosphere
#else
#undef AtmosVec
#endif
#undef ATM_FN
#endif
