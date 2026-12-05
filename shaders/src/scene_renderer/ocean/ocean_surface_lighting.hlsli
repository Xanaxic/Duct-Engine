// Water optics and foam shading from OpenGL-Engine 28e730a, ocean_fft_plan.frag.
#include "ocean_surface_shared.hlsli"
#ifdef DUCT_CSM
#include "../shadows/shadow_sampling.hlsl"
#endif
#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t1, space1);
#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s1, space1);
#ifdef __spirv__
[[vk::binding(2, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float2> slopeData : register(t2, space1);
#ifdef __spirv__
[[vk::binding(2, 1), vk::combinedImageSampler]]
#endif
SamplerState slopeSampler : register(s2, space1);
#ifdef __spirv__
[[vk::binding(7, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> foamDerivatives : register(t7, space1);
#ifdef __spirv__
[[vk::binding(7, 1), vk::combinedImageSampler]]
#endif
SamplerState foamDerivativesSampler : register(s7, space1);
#ifdef __spirv__
[[vk::binding(3, 1), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> foamHistory : register(t3, space1);
#ifdef __spirv__
[[vk::binding(3, 1), vk::combinedImageSampler]]
#endif
SamplerState foamHistorySampler : register(s3, space1);
#ifdef __spirv__
[[vk::binding(4, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> foamDetail : register(t4, space1);
#ifdef __spirv__
[[vk::binding(4, 1), vk::combinedImageSampler]]
#endif
SamplerState foamDetailSampler : register(s4, space1);
#ifdef __spirv__
[[vk::binding(8, 1), vk::combinedImageSampler]]
#endif
Texture2D<float2> capillarySlope : register(t8, space1);
#ifdef __spirv__
[[vk::binding(8, 1), vk::combinedImageSampler]]
#endif
SamplerState capillarySlopeSampler : register(s8, space1);
#ifdef __spirv__
[[vk::binding(9, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> capillaryMoments : register(t9, space1);
#ifdef __spirv__
[[vk::binding(9, 1), vk::combinedImageSampler]]
#endif
SamplerState capillaryMomentsSampler : register(s9, space1);
#include "ocean_atmosphere.hlsli"
#include "ocean_capillary_spectrum.hlsli"
#ifdef __spirv__
[[vk::binding(10, 1), vk::combinedImageSampler]]
#endif
Texture2D<float> macroSunVisibility : register(t10, space1);
#ifdef __spirv__
[[vk::binding(10, 1), vk::combinedImageSampler]]
#endif
SamplerState macroSunSampler : register(s10, space1);
#ifdef __spirv__
[[vk::binding(11, 1), vk::combinedImageSampler]]
#endif
Texture2D<float> macroSkyVisibility : register(t11, space1);
#ifdef __spirv__
[[vk::binding(11, 1), vk::combinedImageSampler]]
#endif
SamplerState macroSkySampler : register(s11, space1);

#ifdef __spirv__
[[vk::binding(12, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> opaqueColor : register(t12, space1);
#ifdef __spirv__
[[vk::binding(12, 1), vk::combinedImageSampler]]
#endif
SamplerState opaqueColorSampler : register(s12, space1);
#ifdef __spirv__
[[vk::binding(13, 1), vk::combinedImageSampler]]
#endif
Texture2D<float> opaqueDepth : register(t13, space1);
#ifdef __spirv__
[[vk::binding(13, 1), vk::combinedImageSampler]]
#endif
SamplerState opaqueDepthSampler : register(s13, space1);
#ifdef __spirv__
[[vk::binding(14, 1), vk::combinedImageSampler]]
#endif
Texture2D<float4> opaqueNormal : register(t14, space1);
#ifdef __spirv__
[[vk::binding(14, 1), vk::combinedImageSampler]]
#endif
SamplerState opaqueNormalSampler : register(s14, space1);

float2 MacroVisibility(float3 position, float2 rest) {
    const float2 worldGrid = (position.xz - ocean.macroAnchor.xy) / 1024.0;
    const float inside = min(min(worldGrid.x, worldGrid.y),
                             min(1.0 - worldGrid.x, 1.0 - worldGrid.y));
    const float strength = ocean.macroSettings.y * smoothstep(0.0, 0.22, inside)
                          * (1.0 - smoothstep(120.0, 340.0, length(position - cameraPosition.xyz)));
    if (strength <= 0.0) return 1.0;
    const float2 uv = (rest - ocean.macroAnchor.xy) / 1024.0;
    if (any(uv < 0.0) || any(uv > 1.0)) return 1.0;
    const float sun = macroSunVisibility.SampleLevel(macroSunSampler, uv, 0);
    const float sky = macroSkyVisibility.SampleLevel(macroSkySampler, uv, 0);
    return lerp(1.0, float2(sun, sky), strength);
}

static const float kWaterEta = 1.333;
static const float kF0 = 0.02037;

float2x2 Inverse2(float2x2 m) {
    return float2x2(m[1][1], -m[0][1], -m[1][0], m[0][0]) / determinant(m);
}

float FoamHash(int2 p) {
    uint n = uint(p.x) * 374761393u + uint(p.y) * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return float((n ^ (n >> 16)) & 0xFFFFu) / 65535.0;
}
float FoamNoise(float2 p, out float2 grad, out float2x2 hessian) {
    const float2 i = floor(p);
    const float2 f = p - i;
    const float2 u = f * f * (3.0 - 2.0 * f);
    const float2 du = 6.0 * f * (1.0 - f);
    const float h00 = FoamHash(int2(i));
    const float h10 = FoamHash(int2(i) + int2(1, 0));
    const float h01 = FoamHash(int2(i) + int2(0, 1));
    const float h11 = FoamHash(int2(i) + int2(1, 1));
    grad = float2(lerp(h10 - h00, h11 - h01, u.y) * du.x,
                lerp(h01 - h00, h11 - h10, u.x) * du.y);
    const float2 ddu = 6.0 - 12.0 * f;
    const float mixed = (h11 - h10 - h01 + h00) * du.x * du.y;
    hessian = float2x2(lerp(h10 - h00, h11 - h01, u.y) * ddu.x, mixed,
                       mixed, lerp(h01 - h00, h11 - h10, u.x) * ddu.y);
    return lerp(lerp(h00, h10, u.x), lerp(h01, h11, u.x), u.y);
}

float4 SampleFoamMaterial(float2 restXZ, float2 restDx, float2 restDy) {
    // Each level contains the combined surface, not a separate wave band.
    // Blend nested world-space histories; summing them would count foam four times.
    float4 material = float4(0.0, 0.0, 0.0, 0.0);
    for (int level = 0; level < 4; ++level) {
        float2 uv = (restXZ - (ocean.foamGrid)[level].xy) / (ocean.foamGrid)[level].z;
        float edge = max(abs(uv.x - 0.5), abs(uv.y - 0.5));
        float blend = 1.0 - smoothstep(0.32, 0.46, edge);
        if (blend <= 0.0) continue;
        float4 state = foamHistory.SampleGrad(foamHistorySampler, float3(uv, level),
                                restDx / ocean.foamGrid[level].z, restDy / ocean.foamGrid[level].z);
        material = lerp(material, state, blend);
    }
    return material;
}

// Sample nested foam histories in material space, not on the displaced crest.
void SampleFoam(float2 restXZ, float2 restDx, float2 restDy,
                out float foam, out float foamOld, out float foamAge) {
    const float4 material = SampleFoamMaterial(restXZ, restDx, restDy);
    foam = material.r;
    foamOld = material.a;
    foamAge = material.b / max(foamOld, 1e-5);
    // Broad, stable variation changes patch strength. This does not remove
    // the FFT field's periodicity; stochastic sampling below removes the
    // separate, much shorter repeat of the photographic detail texture.
    if (foam + foamOld <= 0.0) return;
    float2 unusedGradient;
    float2x2 unusedHessian;
    const float n1 = FoamNoise(restXZ / 96.0, unusedGradient, unusedHessian);
    const float n2 = FoamNoise(restXZ / 256.0 + 37.7, unusedGradient, unusedHessian);
    const float noiseMix = 0.6 * n1 + 0.4 * n2;
    const float variation = 1.0 + (0.25) * (2.0 * noiseMix - 1.0);
    foam *= variation;
    foamOld *= variation;
}


float FresnelWater(float cosine) {
    return kF0 + (1.0 - kF0) * pow(1.0 - clamp(cosine, 0.0, 1.0), 5.0);
}

float BeckmannLambda(float cosine, float2 tangent, float3 spread) {
    float variance = spread.x * tangent.x * tangent.x
        + 2.0 * spread.y * tangent.x * tangent.y + spread.z * tangent.y * tangent.y;
    float a = cosine / sqrt(max(variance, 1e-12));
    if (a >= 1.6) return 0.0;
    return (1.0 - 1.259 * a + 0.396 * a * a) / max(3.535 * a + 2.181 * a * a, 1e-6);
}

float3 GlintTangent(float3 N) {
    const float3 axis = float3(N.y, -N.x, 0.0);
    return normalize(dot(axis, axis) > 1e-8 ? axis : float3(0.0, N.z, -N.y));
}

float SunGlint(float3 N, float3 L, float3 V, float3 nx, float3 ny, float3 extraSpread) {
    float3 H = normalize(L + V + float3(0.0, 1e-6, 0.0));
    float3 T = GlintTangent(N);
    float3 B = cross(N, T);
    float nh = max(dot(N, H), 0.01);
    float2 slope = float2(dot(H, T), dot(H, B)) / nh;
    float2 dx = float2(dot(nx, T), dot(nx, B));
    float2 dy = float2(dot(ny, T), dot(ny, B));
    float alpha = 0.018 / max((ocean.shading.x), 0.25);
    // Twice the slope covariance: a linear pixel footprint has variance
    // (dx*dx' + dy*dy')/12. Preserve its directions instead of adding the
    // largest variation to BOTH axes and smearing isolated sun glints.
    float3 spread = (alpha * alpha) * float3(1, 0, 1)
        + float3(dx.x * dx.x + dy.x * dy.x,
               dx.x * dx.y + dy.x * dy.y,
               dx.y * dx.y + dy.y * dy.y) / 6.0 + extraSpread;
    float det = max(spread.x * spread.z - spread.y * spread.y, 1e-12);
    float exponent = (spread.z * slope.x * slope.x - 2.0 * spread.y * slope.x * slope.y
                      + spread.x * slope.y * slope.y) / det;
    float D = exp(-max(exponent, 0.0)) / (kPi * sqrt(det) * nh * nh * nh * nh);
    float nv = max(dot(N, V), 1e-4), nl = max(dot(N, L), 1e-4);
    float G = 1.0 / (1.0 + BeckmannLambda(nv, float2(dot(V, T), dot(V, B)), spread)
                       + BeckmannLambda(nl, float2(dot(L, T), dot(L, B)), spread));
    // The incident cosine cancels NoL in the BRDF denominator. All terms
    // share the actual wave normal; no specular-only slope amplification.
    return dot(N, V) > 0.0 && dot(N, L) > 0.0 && dot(N, H) > 0.0
        ? FresnelWater(max(dot(V, H), 0.0)) * D * G / (4.0 * nv) : 0.0;
}

// A local quadratic surface fitted to the displaced FFT geometry. Metre-
// scale filtering keeps capillary normals out of the volume boundary.
// This is a local height-field approximation, not an overhanging wave mesh.
struct WaterSurface {
    float2 gradient;
    float2x2 curvature;
    float radius;
};

float3 OpticalSurfacePosition(float2 rest, float footprint, float4 weights) {
    float3 waveOffset = 0.0;
    [unroll] for (uint c = 0; c < 4; ++c) {
        if (weights[c] <= 0.0) continue;
        const float lod = max(log2(footprint * ocean.lighting.w / kLengths[c]), 0.0);
        waveOffset += weights[c] * displacement.SampleLevel(displacementSampler,
            float3(rest / kLengths[c], c), lod).xyz;
    }
    return float3(rest.x, 0.0, rest.y) + waveOffset;
}

WaterSurface FitWaterSurface(float2 rest, float radius, float distanceToEye) {
    const float footprint = radius * 0.5;
    float4 weights;
    [unroll] for (uint c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distanceToEye, ocean.shading.z);
        weights[c] = fade > 1e-3 ? ocean.optics.y * fade : 0.0;
    }
    // Drop the short band when even its longest wave is below the fit's
    // two-sample wavelength. Taper the band before reaching that limit.
    weights.w *= 1.0 - smoothstep(0.5 * kMaxWavelength.w, kMaxWavelength.w, 2.0 * radius);
    float3 p = OpticalSurfacePosition(rest, footprint, weights);
    float3 xp = OpticalSurfacePosition(rest + float2(radius, 0), footprint, weights) - p;
    float3 xm = OpticalSurfacePosition(rest - float2(radius, 0), footprint, weights) - p;
    float3 zp = OpticalSurfacePosition(rest + float2(0, radius), footprint, weights) - p;
    float3 zm = OpticalSurfacePosition(rest - float2(0, radius), footprint, weights) - p;
    float3 pp = OpticalSurfacePosition(rest + float2(radius, radius), footprint, weights) - p;
    float3 mm = OpticalSurfacePosition(rest - float2(radius, radius), footprint, weights) - p;
    float3 tx = (xp - xm) / (2.0 * radius), tz = (zp - zm) / (2.0 * radius);
    float2x2 jacobian = transpose(float2x2(tx.xz, tz.xz));
    // Folding patches are not single-valued height fields. Regularize only
    // this optical fit; leave displacement, foam and glint normals intact.
    float validity = smoothstep(0.12, 0.45, determinant(jacobian));
    jacobian = float2x2(1.0, 0.0, 0.0, 1.0) * (1.0 - validity) + jacobian * validity;
    float2x2 invJ = Inverse2(jacobian);
    WaterSurface surface;
    surface.radius = radius;
    surface.gradient = mul(transpose(invJ), float2(tx.y, tz.y));
    surface.gradient /= max(1.0, length(surface.gradient) / 3.0);
    float3 xx = (xp + xm) / (radius * radius);
    float3 zz = (zp + zm) / (radius * radius);
    float3 xz = (pp + mm - xp - xm - zp - zm) / (2.0 * radius * radius);
    float3 h = float3(xx.y - dot(surface.gradient, xx.xz),
                  xz.y - dot(surface.gradient, xz.xz),
                  zz.y - dot(surface.gradient, zz.xz));
    surface.curvature = mul(mul(transpose(invJ), float2x2(h.x, h.y, h.y, h.z)), invJ);
    float magnitude = max(length(surface.curvature[0]), length(surface.curvature[1]));
    surface.curvature *= validity / max(1.0, magnitude / 0.8);
    return surface;
}

void DisplacedSurfaceTangents(float2 rest, float2 restDx, float2 restDy, float distance,
                              out float3 tx, out float3 tz) {
    tx = float3(1, 0, 0);
    tz = float3(0, 0, 1);
    [unroll] for (uint c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        const float weight = fade * ocean.optics.y;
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

float3 PositiveCovariance(float3 m) {
    const float mid = 0.5 * (m.x + m.z);
    const float2 d = float2(0.5 * (m.x - m.z), m.y);
    const float r = length(d);
    const float hi = max(mid + r, 0.0), lo = max(mid - r, 0.0);
    const float2 axis = r > 1e-8 ? d * ((hi - lo) / (2.0 * r)) : float2(0.0, 0.0);
    const float mean = 0.5 * (hi + lo);
    return float3(mean + axis.x, axis.y, mean - axis.x);
}

float3 ApplyCapillary(float2 rest, float2 dx, float2 dy, float distance, float foam,
                      float3 tx, float3 tz, float3 V, inout float3 N) {
    if (ocean.capillary.w == 0.0) return 0.0;
    const float4 a = float4(tx.xz, tz.xz);
    const float sum2 = dot(a, a);
    const float det = a.x * a.w - a.y * a.z;
    const float sigmaMax = sqrt(max(0.0, 0.5 * (sum2 + sqrt(max(sum2 * sum2 - 4.0 * det * det, 0.0)))));
    const float sigmaMin = sigmaMax > 0.0 ? abs(det) / sigmaMax : 0.0;
    if (sigmaMin < 0.15) return 0.0;
    const float footprint = max(length(dx), length(dy));
    const float keep = (1.0 - smoothstep(0.015, 0.08, footprint))
                     * (1.0 - smoothstep(40.0, 140.0, distance));
    uint resolution, height;
    capillarySlope.GetDimensions(resolution, height);
    const float lod = log2(max(footprint * resolution / kCapillaryLength, 1.0));
    const float2 uv = rest / kCapillaryLength;
    const float2 mean = capillarySlope.SampleLevel(capillarySlopeSampler, uv, lod);
    const float3 Q = capillaryMoments.SampleLevel(capillaryMomentsSampler, uv, lod).xyz;
    const float transmission = (1.0 - foam) * ocean.capillary.w * ocean.optics.y
                             * smoothstep(0.15, 0.25, sigmaMin);
    const float2 s = transmission * keep * mean;
    const float3 C = cross(tz, tx);
    const float3 dX = cross(tz, float3(0, 1, 0));
    const float3 dZ = cross(float3(0, 1, 0), tx);
    const float3 resolved = C + s.x * dX + s.y * dZ;
    N = WaterShadingNormal(resolved, V);
    const float3 T = GlintTangent(N), B = cross(N, T);
    // Differentiate the complete normal map, including normalStrength and
    // the grazing projection. Express both columns in the actual BRDF basis.
    const float h = 0.001;
    const float3 Nx = (WaterShadingNormal(resolved + h * dX, V) -
                       WaterShadingNormal(resolved - h * dX, V)) / (2.0 * h);
    const float3 Nz = (WaterShadingNormal(resolved + h * dZ, V) -
                       WaterShadingNormal(resolved - h * dZ, V)) / (2.0 * h);
    const float2 mt = -float2(dot(T, Nx), dot(T, Nz));
    const float2 mb = -float2(dot(B, Nx), dot(B, Nz));
    const float3 covariance = PositiveCovariance(Q - keep * keep * float3(mean.x * mean.x,
                                      mean.x * mean.y, mean.y * mean.y)) + ocean.capillary.xyz;
    const float2x2 missing = float2x2(covariance.x, covariance.y, covariance.y, covariance.z);
    return 2.0 * transmission * transmission * PositiveCovariance(float3(
        dot(mt, mul(missing, mt)), dot(mt, mul(missing, mb)), dot(mb, mul(missing, mb))));
}

// First exit of a ray through y = gradient.x*x + gradient.y*z + xz'Hxz/2.
// Distances are measured from a position inside the water, in metres. Stable
// roots matter at almost-flat crests, where the quadratic term tends to zero.
float WaterExitDistance(float3 position, float3 direction, float2 gradient, float2x2 curvature) {
    float a = -0.5 * dot(direction.xz, mul(curvature, direction.xz));
    float b = direction.y - dot(gradient, direction.xz)
        - dot(position.xz, mul(curvature, direction.xz));
    float c = position.y - dot(gradient, position.xz) - 0.5 * dot(position.xz, mul(curvature, position.xz));
    if (c >= 0.0) return 0.0;
    if (abs(a) < 1e-5) return b > 1e-5 ? min(-c / b, 80.0) : 80.0;
    float discriminant = b * b - 4.0 * a * c;
    if (discriminant <= 0.0) return 80.0;
    float root = sqrt(discriminant);
    float q = -0.5 * (b + (b >= 0.0 ? root : -root));
    float t0 = q / a, t1 = abs(q) > 1e-8 ? c / q : 80.0;
    float distance = min(t0 > 0.0 ? t0 : 80.0, min(t1 > 0.0 ? t1 : 80.0, 80.0));
    // A tangential intersection of an extrapolated concave fit is unstable:
    // tiny wave changes can switch a short path to no exit. Fade that uncertain
    // root instead of painting a hard moving boundary into the water body.
    float confidence = a < 0.0
        ? smoothstep(0.0, 0.2, discriminant / max(b * b + abs(4.0 * a * c), 1e-6)) : 1.0;
    return lerp(80.0, distance, confidence);
}

float HenyeyGreenstein(float cosine, float g) {
    float denominator = 1.0 + g * g - 2.0 * g * clamp(cosine, -1.0, 1.0);
    return (1.0 - g * g) / (4.0 * kPi * denominator * sqrt(denominator));
}

float LocalWaterExitDistance(float3 position, float3 direction, WaterSurface surface) {
    float localPath = WaterExitDistance(position, direction, surface.gradient, surface.curvature);
    float2 exitPosition = position.xz + direction.xz * localPath;
    float confidence = 1.0 - smoothstep(surface.radius, surface.radius * 2.0, length(exitPosition));
    // A local ripple cannot bend the boundary of the entire water column.
    // Outside the measured patch, use the mean horizontal surface instead
    // of extrapolating a parabola into an imaginary mountain or bowl.
    float deepPath = direction.y > 1e-4 ? clamp(-position.y / direction.y, 0.0, 80.0) : 80.0;
    return lerp(deepPath, localPath, confidence);
}

float3 WaterScattering(WaterSurface surface, float3 V, float3 L, float3 sun, float3 sky,
                     float bubbleCoverage, float waterLimit, float3 finiteRay,
                     out float lightPath, out float3 directScatter) {
    float3 sigmaS = max((ocean.water.rgb), float3(0.0, 0.0, 0.0));
    float3 sigmaT = max((ocean.absorption.rgb) + sigmaS, 1e-4);
    float3 macroNormal = normalize(float3(-surface.gradient.x, 1.0, -surface.gradient.y));
    // Face the visible water boundary before entering the medium. Detail
    // normals still drive surface glints; they cannot carve the water volume.
    if (dot(macroNormal, V) < 0.05) macroNormal = normalize(macroNormal + V * (0.05 - dot(macroNormal, V)));
    float3 viewRay = waterLimit < 1e8 ? finiteRay : refract(-V, macroNormal, 1.0 / kWaterEta);
    float viewLimit = LocalWaterExitDistance(-macroNormal * 0.02, viewRay, surface);
    float reach = min(min(max(ocean.absorption.w, 1.0), viewLimit), waterLimit);
    float3 scatter = float3(0.0, 0.0, 0.0);
    directScatter = float3(0.0, 0.0, 0.0);
    lightPath = 0.0;
    float3 viewTransmittance = 1.0;
    const float bubbleSurfaceExtinction = 0.52 * bubbleCoverage; // inverse metres
    const float bubbleHeight = 0.55;
    // Quadratic spacing resolves thin near-surface paths. View attenuation
    // is integrated exactly per segment; incident light is sampled at its midpoint.
    for (int i = 0; i < 6; ++i) {
        float a = float(i) / 6.0, b = float(i + 1) / 6.0;
        float begin = reach * a * a, end = reach * b * b;
        float3 position = viewRay * (0.5 * (begin + end)) - macroNormal * 0.02;
        float airEstimate = LocalWaterExitDistance(position, L, surface);
        float2 entryXZ = position.xz + L.xz * airEstimate;
        float entryConfidence = 1.0 - smoothstep(surface.radius, surface.radius * 2.0, length(entryXZ));
        float2 entryGradient = (surface.gradient + mul(surface.curvature, entryXZ)) * entryConfidence;
        float3 entryNormal = normalize(float3(-entryGradient.x, 1.0, -entryGradient.y));
        float incidence = max(dot(entryNormal, L), 0.0);
        float3 toLight = -refract(-L, entryNormal, 1.0 / kWaterEta);
        float distance = LocalWaterExitDistance(position, toLight, surface);
        if (i == 1) lightPath = distance;
        const float depth = max(dot(-position, macroNormal), 0.0);
        const float relativeDepth = depth / bubbleHeight;
        const float profile = exp(-relativeDepth);
        const float bubbleExtinction = bubbleSurfaceExtinction * profile;
        const float3 segmentExtinction = sigmaT + bubbleExtinction;
        const float3 transmission = exp(-segmentExtinction * (end - begin));
        const float3 weight = viewTransmittance * (1.0 - transmission) / segmentExtinction;
        viewTransmittance *= transmission;
        const float phase = HenyeyGreenstein(dot(viewRay, toLight), 0.5);
        const float3 bubbleScatter = 0.99 * bubbleExtinction * ocean.bubbles.rgb;
        // Integrate the exponential bubble profile along the path to the boundary.
        const float layerIntegral = relativeDepth > 1e-4 ? (1.0 - profile) / relativeDepth : 1.0;
        const float bubbleAverage = bubbleSurfaceExtinction * layerIntegral;
        // Preserve full extinction on the view path. Multiple scattering
        // restores light into the bubble plume on the incident path.
        const float3 transport = sigmaT + 0.25 * bubbleAverage;
        const float3 directPhase = sigmaS * phase + bubbleScatter / (4.0 * kPi);
        const float3 direct = sun * (1.0 - FresnelWater(incidence))
                            * exp(-transport * distance);
        directScatter += weight * direct * directPhase * ocean.lighting.y;
        scatter += weight * (sigmaS + bubbleScatter) * sky * exp(-transport * depth)
                 * ocean.water.w * 0.5;
    }
    return scatter + directScatter * (ocean.shading.y);
}

// Stochastic triangular tiling. Each vertex owns a stable offset/rotation;
// adjacent triangles share those samples, so there are no random tile seams.
float3 FoamHash(float2 p) {
    float3 q = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yxz + 33.33);
    return frac((q.xxy + q.yzz) * q.zyx);
}

static const float kFoamDetailMean = 0.411;

float FoamTile(float2 p, float2 cell, float2 dx, float2 dy, float seed) {
    float3 random = FoamHash(cell + seed);
    float angle = random.z * 6.2831853;
    float2x2 rotation = float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));
    const float2 tileUv = mul(rotation, p) + random.xy * 11.7;
    const float2 tileDx = mul(rotation, dx), tileDy = mul(rotation, dy);
    const float raw = foamDetail.SampleGrad(foamDetailSampler, tileUv, tileDx, tileDy).r;
    // Mip 7 is the 4x4 local mean of the 512x512 foam photograph.
    const float low = foamDetail.SampleLevel(foamDetailSampler, tileUv, 7.0).r;
    const float lod = 0.5 * log2(max(dot(tileDx, tileDx), dot(tileDy, tileDy)) * (512.0 * 512.0) + 1e-8);
    const float fade = 1.0 - smoothstep(5.0, 7.0, lod);
    return saturate(raw - 0.75 * (low - kFoamDetailMean) * fade);
}

float FoamTexture(float2 position, float2 positionDx, float2 positionDy,
                  float scale, float seed) {
    float2 p = position / scale;
    float2 dx = positionDx / scale, dy = positionDy / scale;
    float2 grid = float2(p.x - 0.57735027 * p.y, 1.15470054 * p.y) * 0.85;
    float2 cell = floor(grid), f = frac(grid);
    float2 c0, c1, c2;
    float3 w;
    if (f.x + f.y < 1.0) {
        c0 = cell; c1 = cell + float2(1, 0); c2 = cell + float2(0, 1);
        w = float3(1.0 - f.x - f.y, f.x, f.y);
    } else {
        c0 = cell + float2(1, 1); c1 = cell + float2(0, 1); c2 = cell + float2(1, 0);
        w = float3(f.x + f.y - 1.0, 1.0 - f.x, 1.0 - f.y);
    }
    w *= w;
    w /= dot(w, float3(1.0, 1.0, 1.0));
    float3 samples = float3(FoamTile(p, c0, dx, dy, seed),
                        FoamTile(p, c1, dx, dy, seed),
                        FoamTile(p, c2, dx, dy, seed));
    // Preserve variance around the detrended mean across triangle boundaries.
    return saturate(kFoamDetailMean + dot(w, samples - kFoamDetailMean) * rsqrt(dot(w, w)));
}

float FoamLace(float2 p, float2 dx, float2 dy, float coarseWeight, float seed) {
    const float fine = FoamTexture(p, dx, dy, 3.6, seed);
    const float coarse = FoamTexture(p, dx, dy, 9.2, seed + 36.0);
    return lerp(fine, coarse, coarseWeight);
}

float FreshFoamCoverage(float amount, float detail) {
    float core = amount / (amount + 1.0);
    // Keep thin foam unchanged. As fresh foam packs into a dense crest,
    // lower the texture's black position until the small water gaps close.
    // Opacity still follows core; the texture continues to shape the normal.
    float packing = smoothstep(0.40, 2.10, amount);
    float blackPoint = 0.32 * core + 0.52 * packing;
    return core * smoothstep(0.26 - blackPoint, 0.72 - blackPoint, detail);
}

float2 FoamDownwind() {
    float2 wind;
    sincos(ocean.foamTransport.x, wind.y, wind.x);
    return wind;
}

float AgedFoamTexture(float2 p, float2 dx, float2 dy, float ageBlend, float2 driftScaleGradient,
                      float coarseWeight) {
    const float2 wind = FoamDownwind();
    const float2 crosswind = float2(-wind.y, wind.x);
    // Sum curls of two independent stream functions in unscaled rest metres.
    // Their Hessians give the warp differential without screen derivatives in this branch.
    const float t = ocean.projection.z;
    float2 g14, g65;
    float2x2 h14, h65;
    FoamNoise((p - 0.16 * t * wind) / 14.0, g14, h14);
    FoamNoise((p - 0.09 * t * wind) / 6.5 + float2(17.3, 41.7), g65, h65);
    const float2 gradient = 2.1 * g14 + 0.95 * g65;
    const float2x2 hessian = (2.1 / 14.0) * h14 + (0.95 / 6.5) * h65;
    const float2x2 curlJacobian = float2x2(-hessian[1], hessian[0]);
    p += float2(-gradient.y, gradient.x);
    dx += mul(curlJacobian, dx);
    dy += mul(curlJacobian, dy);

    float2 unusedGradient;
    float2x2 unusedHessian;
    const float pools = lerp(FoamNoise(p / 12.0, unusedGradient, unusedHessian),
                             FoamNoise(p / 26.0 + 31.7, unusedGradient, unusedHessian), coarseWeight);
    const float macroMask = smoothstep(0.38, 0.68, pools);

    const float2x2 grain = float2x2(0.72 * wind, crosswind);
    const float2 fineP = mul(grain, p) - float2(1.4 * ageBlend, 0.0);
    const float2 fineDx = mul(grain, dx) - float2(driftScaleGradient.x, 0.0);
    const float2 fineDy = mul(grain, dy) - float2(driftScaleGradient.y, 0.0);
    const float lace = FoamLace(fineP, fineDx, fineDy, coarseWeight, 17.0);
    return macroMask * (0.35 + 0.65 * lace);
}

void FoamCoverage(float2 p, float2 dx, float2 dy, float activeAmount, float residualAmount,
                  float ageBlend, float2 driftScaleGradient, float coarseWeight, out float activeCoverage,
                  out float residualCoverage, out float relief, out float plumeDetail) {
    float freshTexture = 0.0;
    [branch] if (activeAmount > 0.0) {
        float2 grad;
        float2x2 hessian;
        FoamNoise(p / 6.9 + float2(19.7, 3.1), grad, hessian);
        const float2 bend = 0.83 * float2(-grad.y, grad.x);
        const float2x2 jacobian = (0.83 / 6.9) * float2x2(-hessian[1], hessian[0]);
        freshTexture = FoamLace(p + bend, dx + mul(jacobian, dx), dy + mul(jacobian, dy), coarseWeight, 0.0);
    }
    float oldTexture = 0.0;
    [branch] if (residualAmount > 0.0)
        oldTexture = AgedFoamTexture(p, dx, dy, ageBlend, driftScaleGradient, coarseWeight);
    activeCoverage = FreshFoamCoverage(activeAmount, freshTexture);
    const float sheet = 1.0 - exp(-residualAmount / 3.8);
    // Dilute residual sheets open holes instead of tinting all the intervening water.
    const float holeEdge = lerp(0.76, 0.10, sheet * (1.0 - 0.24 * ageBlend));
    const float filaments = smoothstep(holeEdge, holeEdge + 0.23, oldTexture);
    residualCoverage = filaments * lerp(0.92, 0.72, ageBlend) * smoothstep(0.0, 0.14, sheet);
    relief = (freshTexture * activeCoverage + 0.25 * oldTexture * residualCoverage) * 0.014;
    plumeDetail = smoothstep(0.12, 0.76, freshTexture);
}

float3 FoamNormal(float3 normal, float2 heightGradient, float3 px, float3 py) {
    // Use the same texture relief that determined coverage.

    float3 tx = cross(py, normal), ty = cross(normal, px);
    float det = dot(px, tx);
    float inverseDet = sign(det) / max(abs(det), 1e-6);
    float3 gradient = (heightGradient.x * tx + heightGradient.y * ty) * inverseDet;
    gradient /= max(1.0, length(gradient) / 0.6);
    return normalize(normal - gradient * (ocean.foamOptics.z) * 4.0);
}

#include "../shared/opaque_water_receiver.hlsli"
#include "ocean_caustic_optics.hlsli"
#include "ocean_waterline.hlsli"

float4 main(SurfaceVaryings input) : SV_Target0 {
    const float3 vWorldPos = input.world;
    const float2 rest = input.rest;
    const float2 uv = (input.position.xy - viewportOriginInvExtent.xy) * viewportOriginInvExtent.zw;
    const MediumRay ray = MediumPixelRay(uv);
    const float pixelAngle = max(fwidth(ray.direction.y), 1e-6);
    const float rayDistance = dot(vWorldPos - ray.origin, ray.direction);
    const float horizonBlend = ocean.lighting.z > 0.0
        ? smoothstep(0.72, 0.98, rayDistance / ray.farDistance) : 0.0;
    const float3 V = -ray.direction;
    const float3 L = dot(lightDirectionIntensity.xyz, lightDirectionIntensity.xyz) > 0.0
        ? normalize(lightDirectionIntensity.xyz) : float3(0, 1, 0);
    const float distanceToEye = length(vWorldPos - cameraPosition.xyz);
    const float cascadeDistance = OceanDistance(rest);
    const float2 restDx = ddx(rest), restDy = ddy(rest);
    const float3 worldDx = ddx(vWorldPos), worldDy = ddy(vWorldPos);
    const float radius = clamp(2.0 * max(length(restDx), length(restDy)), 1.5, 12.0);

    float3 tx, tz;
    DisplacedSurfaceTangents(rest, restDx, restDy, cascadeDistance, tx, tz);
    float3 N = WaterShadingNormal(cross(tz, tx), V);
    const float3 dnX = ddx(N), dnY = ddy(N);

    const bool shadeSurface = horizonBlend < 1.0 || ocean.foamOptics.w != 0.0;
    float rawFoam = 0.0, rawFoamOld = 0.0, foamAge = 0.0;
    [branch] if (shadeSurface)
        SampleFoam(rest, restDx, restDy, rawFoam, rawFoamOld, foamAge);
    const float activeFoam = max(rawFoam * ocean.foamOptics.x, 0.0);
    const float residualFoam = max(rawFoamOld * ocean.foamOptics.x, 0.0);
    const float ageBlend = smoothstep(0.25, 3.5, foamAge);
    const float2 driftScaleGradient = 1.4 * float2(ddx(ageBlend), ddy(ageBlend));
    const bool hasFoam = activeFoam + residualFoam > 1e-4;
    float activeCoverage = 0.0, residualCoverage = 0.0, foamRelief = 0.0, plumeDetail = 0.0;
    [branch] if (hasFoam) {
        const float coarseWeight = lerp(0.25, 0.55, smoothstep(12.0, 55.0, distanceToEye));
        FoamCoverage(rest, restDx, restDy, activeFoam, residualFoam, ageBlend, driftScaleGradient, coarseWeight,
                     activeCoverage, residualCoverage, foamRelief, plumeDetail);
    }
    const float3 geometricN = GeometricWaterNormal(cross(tz, tx));
    WaterlineSample waterline = (WaterlineSample)0;
    if (shadeSurface)
        waterline = RefractedReceiver(uv, input.position.z, vWorldPos, geometricN, distanceToEye);
    const float relief = foamRelief * (1.0 - smoothstep(20.0, 80.0, distanceToEye));
    const float2 reliefGradient = float2(ddx(relief), ddy(relief));
    [branch] if (!shadeSurface)
        return float4(OceanHorizonColor(uv, ray, pixelAngle), 1.0);

    // A below-horizon sun cannot light either the sea or its foam.
    const float2 macroVisibility = MacroVisibility(vWorldPos, rest);
    float sceneShadow = 1.0;
#ifdef DUCT_CSM
    if (L.y > 0.0 && lightDirectionIntensity.w > 0.0)
        sceneShadow = SampleShadowCSM(vWorldPos, geometricN, L, input.position.xy);
#endif
    const float3 sun = lightColorAmbient.xyz * lightDirectionIntensity.w
                       * smoothstep(-0.015, 0.035, L.y) * macroVisibility.x * sceneShadow;
    const float foam = 1.0 - (1.0 - activeCoverage) * (1.0 - residualCoverage);
    if (uint(ocean.foamOptics.w) == 13u)
        return float4(activeCoverage, (1.0 - activeCoverage) * residualCoverage, foam, 1.0);
    const float agedRatio = residualCoverage / max(activeCoverage + residualCoverage, 1e-4);

    const float3 extraSpread = ApplyCapillary(rest, restDx, restDy, distanceToEye, foam, tx, tz, V, N);
    const float F = FresnelWater(dot(N, V));
    // Keep the directional covariance of the footprint in the direct glint.
    const float macroVariance = min(0.04, 0.25 * (dot(dnX, dnX) + dot(dnY, dnY)));
    // Average the two tangent-axis variances; the Beckmann spread is twice covariance.
    const float capillaryVariance = 0.25 * (extraSpread.x + extraSpread.z);
    const float alpha = max(ocean.optics.z * ocean.optics.z, 0.025);
    const float alpha2 = clamp(alpha * alpha + macroVariance + capillaryVariance, 0.000625, 1.0);
    const float3 specular = sun * SunGlint(N, L, V, dnX, dnY, extraSpread);
    const float3 R = reflect(-V, N);
    const float reflectionMip = pow(alpha2, 0.25) * ocean.projection.w;
    const float3 skyIrradiance = irradianceCubemap.SampleLevel(irradianceCubemapSampler, float3(0, 1, 0), 0).rgb;
    WaterSurface surface = {float2(0, 0), float2x2(0, 0, 0, 0), radius};
    const float fitWeight = (1.0 - smoothstep(520.0, 600.0, distanceToEye))
                          * (1.0 - smoothstep(0.90, 0.98, horizonBlend));
    [branch] if (fitWeight > 0.0) {
        surface = FitWaterSurface(rest, radius, cascadeDistance);
        surface.gradient *= fitWeight;
        surface.curvature *= fitWeight;
    }
    float lightPath;
    float3 directScatter;
    // Surface lace survives transport; submerged bubbles do not live that long.
    const float youngTrail = residualFoam * (1.0 - smoothstep(1.0, 4.5, foamAge));
    const float breakingCore = smoothstep(0.12, 0.72, 1.0 - exp(-1.2 * activeFoam));
    const float bubbleCoverage = plumeDetail * breakingCore
                               * (0.9 + 0.1 * (1.0 - exp(-0.6 * youngTrail)));
    const float waterLimit = waterline.solid ? waterline.distance : 1e8;
    const float3 path = waterline.position - vWorldPos;
    const float3 waterRay = waterline.solid && waterLimit > 1e-6 ? path / waterLimit : -V;
    // Start at the same rasterized boundary for colour, attenuation and reflection.
    const float waterEdge = waterline.solid ? smoothstep(0, 0.08, waterline.distance) : 1.0;
    float3 scatter = WaterScattering(surface, V, L, sun, skyIrradiance * macroVisibility.y,
                                     bubbleCoverage, waterLimit, waterRay, lightPath, directScatter);
    const float3 horizon = HorizonRadiance(ray.direction.xz, 0.0);
    const float skyVisibility = smoothstep(-0.16, 0.18, R.y);
    float3 reflectedWater = scatter * 0.55 + horizon * 0.25;
    [branch] if (skyVisibility > 0.0)
        reflectedWater = lerp(reflectedWater, EnvironmentRadiance(R, reflectionMip), skyVisibility);
    const float3 reflection = F * reflectedWater * ocean.lighting.x;
    float3 transmitted = 0;
    if (waterline.solid) {
        float3 hdr = waterline.opaqueHdr;
        const float3 sigma = ocean.absorption.rgb + ocean.water.rgb;
        const float causticEdge = waterEdge * smoothstep(0, 0.08, max(vWorldPos.y - waterline.position.y, 0));
        if (ocean.interaction.y * causticEdge > 0 && ocean.interaction.z > 0 && L.y > 0 &&
            lightDirectionIntensity.w > 0) {
            ReceiverHit receiver;
            if (ReadReceiver(waterline.uv, receiver)) {
                // Decode the packed material at a real texel. Filtering this
                // tag as if it were opacity would mix RGB bitfields.
                const WaterReceiver material =
                    UnpackWaterReceiver(opaqueColor.Load(int3(receiver.uv * ReceiverExtent(), 0)).a);
                [branch] if (material.sunVisibility > 0.0) {
                    float3 nr = ReceiverNormal(receiver);
                    if (dot(nr, nr) > 0.5) {
                        float3 response = material.diffuse * lightColorAmbient.rgb *
                                          lightDirectionIntensity.w / kPi;
                        receiver.p = waterline.position;
                        float3 incoming =
                            ReceiverSunlight(receiver, nr, L, sigma, material.sunVisibility);
                        // Remove the sun exactly as the opaque pass shadowed it.
                        float3 air = min(hdr, response * max(dot(nr, L), 0) * material.sunVisibility);
                        float strength = ocean.interaction.y * causticEdge;
                        hdr = max(0, hdr + response * incoming * strength - air * saturate(strength));
                    }
                }
            }
        }
        transmitted = hdr * exp(-sigma * waterLimit);
    }
    float3 color = (1 - waterEdge * F) * (waterEdge * scatter + transmitted)
                 + waterEdge * (specular + reflection);

    [branch] if (hasFoam && foam > 0.0) {
        const float3 Nfoam = FoamNormal(N, reliefGradient, worldDx, worldDy);
        const float ageTint = lerp(1.0, ocean.foamOptics.y, smoothstep(0.0, 3.0, foamAge));
        const float3 foamAlbedo = ocean.whitecap.rgb * lerp(1.0, ageTint, agedRatio);
        const float3 foamSky = irradianceCubemap.SampleLevel(irradianceCubemapSampler, Nfoam, 0).rgb;
        const float3 foamLit = foamAlbedo * (foamSky * (ocean.lighting.x * macroVisibility.y) + sun * max(dot(Nfoam, L), 0.0) / kPi);
        color = lerp(color, foamLit, foam);
    }

    // March the air immediately in front of the water hit. Back-project the
    // sample toward its windward foot; the visible mist need not be directly
    // above the foam sampled by this fragment.
    const float U = ocean.foamTransport.z;
    [branch] if (ocean.foamTransport.w > 0.0 && U > 9.0) {
        const float2 wind = FoamDownwind();
        const float relativeWind = ocean.foamTransport.y;
        const float windGate = smoothstep(9.0, 15.0, U);
        const float2x2 mistAxes = float2x2(wind, float2(-wind.y, wind.x));
        const float2 mistDx = mul(mistAxes, restDx), mistDy = mul(mistAxes, restDy);
        const float2 broadFreq = float2(0.18, 0.85), fineFreq = float2(0.41, 1.9);
        const float broadKeep = 1.0 - smoothstep(0.4, 1.0, max(length(mistDx * broadFreq), length(mistDy * broadFreq)));
        const float fineKeep = 1.0 - smoothstep(0.4, 1.0, max(length(mistDx * fineFreq), length(mistDy * fineFreq)));
        // Round the abs/max cusps in a narrow grazing band, including the path cap.
        const float grazingBand = 0.025;
        const float d = max(grazingBand - abs(V.y), 0.0);
        const float absElevation = abs(V.y) + d * d / (2.0 * grazingBand);
        const float rise = 0.5 * (V.y + absElevation) + 0.20;
        const float path = 0.9 / (absElevation + 0.25);
        const float capBlend = max(0.08 - abs(path - 3.5), 0.0);
        const float stepLength = (min(path, 3.5) - capBlend * capBlend / 0.32) / 3.0;
        float integratedDensity = 0.0;
        [unroll] for (uint j = 0; j < 3; ++j) {
            const float t = (float(j) + 0.5) * stepLength;
            const float height = rise * t;
            const float2 foot = rest + V.xz * t - wind * (3.0 * height);
            const float fresh = SampleFoamMaterial(foot, restDx, restDy).r;
            // Active load was born from convergent, convex breaking water.
            // Use it at the upwind foot to estimate the water tongue scale.
            const float breaking = smoothstep(0.38, 0.92, 1.0 - exp(-max(fresh * ocean.foamOptics.x, 0.0)));
            const float tongue = lerp(0.00025, 0.003, breaking);
            const float weber = (1.225 / 0.074) * relativeWind * relativeWind * tongue;
            [branch] if (breaking > 0.0) {
                const float2 uvMist = mul(mistAxes, foot - wind * (0.75 * U * ocean.projection.z));
                float2 unusedGradient;
                float2x2 unusedHessian;
                const float broad = FoamNoise(uvMist * broadFreq, unusedGradient, unusedHessian);
                const float fine = FoamNoise(uvMist * fineFreq + float2(23.1, 7.9), unusedGradient, unusedHessian);
                const float grain = 0.5 + 0.62 * broadKeep * (broad - 0.5)
                                        + 0.38 * fineKeep * (fine - 0.5);
                const float wisps = smoothstep(0.22, 0.66, grain);
                integratedDensity += breaking * smoothstep(1.0, 4.0, weber) * wisps * exp(-height / 0.55);
            }
        }
        [branch] if (integratedDensity > 0.0) {
            const float opticalDepth =
                1.6 * windGate * ocean.foamTransport.w * integratedDensity * stepLength;
            const float maxOpticalDepth = 0.14;
            const float transmittance =
                exp(-maxOpticalDepth * (1.0 - exp(-opticalDepth / maxOpticalDepth)));
            // The solar direction points toward the light; the incident ray points away from it.
            const float cosine = -dot(V, L);
            const float phase = 0.70 * HenyeyGreenstein(cosine, 0.82)
                              + 0.30 * HenyeyGreenstein(cosine, -0.15);
            const float3 incident = 0.99 * (sun * phase +
                skyIrradiance * (ocean.lighting.x * macroVisibility.y));
            color = transmittance * color + (1.0 - transmittance) * incident;
        }
    }

    const float horizontalDistance = length(vWorldPos.xz - cameraPosition.xz);
    color = lerp(color, horizon, 1.0 - exp(-0.0015 * horizontalDistance));
    switch (uint(ocean.foamOptics.w)) {
    case 1: return float4(N * 0.5 + 0.5, 1);
    case 2: return float4(F, F, F, 1);
    case 3: return float4(specular, 1);
    case 4: return float4(scatter, 1);
    case 5: return float4(reflection, 1);
    case 6: return float4(foam, foam, foam, 1);
    case 7: return float4(lerp(float3(0.2, 0.4, 1), float3(1, 0.3, 0.2), input.lod / 11.0), 1);
    case 8: return float4(agedRatio, agedRatio, agedRatio, 1);
    case 9: return float4(rawFoam, rawFoam, rawFoam, 1);
    case 10: return float4(rawFoamOld, rawFoamOld, rawFoamOld, 1);
    case 11: return float4(lightPath / 12.0, lightPath / 12.0, lightPath / 12.0, 1);
    case 12: return float4(skyVisibility, skyVisibility, skyVisibility, 1);
    }
    color = ApplyCameraMedium(max(color, 0.0), uv, ray, clamp(rayDistance, 0.0, ray.farDistance), false);
    [branch] if (horizonBlend > 0.0)
        color = lerp(color, OceanHorizonColor(uv, ray, pixelAngle), horizonBlend);
    return float4(color, 1.0);
}
