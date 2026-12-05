void DisplacedSurfaceTangents(float2 rest, float2 restDx, float2 restDy, float distance,
                              out float3 tx, out float3 tz, float4 bandGain = 1.0) {
    tx = float3(1, 0, 0);
    tz = float3(0, 0, 1);
    [unroll] for (uint c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        const float weight = (fade * ocean.optics.y) * bandGain[c];
        const float dWeight = weight * CascadeChoppiness(c, ocean.bubbles.w);
        const float wavelength = kLengths[c];
        const float3 uv = float3(rest / wavelength, c);
        const float2 dx = restDx / wavelength, dy = restDy / wavelength;
        const float2 slope = slopeData.SampleGrad(slopeSampler, uv, dx, dy);
        const float4 differential = foamDerivatives.SampleGrad(foamDerivativesSampler, uv, dx, dy);
        const float3 jacobian = differential.xyz;
        tx += float3(dWeight * jacobian.x, weight * slope.x, dWeight * jacobian.z);
        tz += float3(dWeight * jacobian.z, weight * slope.y, dWeight * jacobian.y);
    }
}

float3 GeometricWaterNormal(float3 normal) {
    return dot(normal, normal) > 1e-12 ? normalize(normal) : float3(0, 1, 0);
}

float3 VisibleWaterNormal(float3 normal, float3 view) {
    const float cosine = dot(normal, view);
    const float minimum = 0.02;
    if (cosine >= 2.0 * minimum) return normal;
    const float t = saturate(cosine / (2.0 * minimum));
    const float target = minimum * (1.0 + t * t);
    const float3 tangent = normal - view * cosine;
    // Preserve the tangent direction through grazing, instead of flipping
    // it. The floor on tangent length keeps the antipode continuous too.
    return normalize(tangent * sqrt(saturate(1.0 - target * target))
                     + view * (target * max(length(tangent), minimum)));
}

float3 WaterShadingNormal(float3 geometric, float3 view) {
    const float3 n = GeometricWaterNormal(geometric);
    return VisibleWaterNormal(normalize(float3(n.x * ocean.optics.w, n.y, n.z * ocean.optics.w)), view);
}
