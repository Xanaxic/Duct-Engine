// Coupled determinant, curvature, relief, and area from ocean_fft_plan_foam_source.comp.
#include "ocean_contact.hlsli"
struct FoamConstants {
    float4 origins[2]; // world XZ of the four foam domains, two per vector
    float4 camera, wave, birth, transport;
    float4 contact;       // impact width (m), significant amplitude (m), heading, backwash (m/s)
    float4 contactSections; // cross-section heights relative to sea level (m)
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<FoamConstants> foam : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> derivatives : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState derivativesSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2DArray<float4> foamSource : register(u2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float2> slopeData : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState slopeSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("rg16f")]]
#endif
RWTexture2DArray<float2> foamVelocity : register(u4);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> contactDistance : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState contactSampler : register(s5, space0);

// Contact foam lives as long as the longest breaking crest.
static const float kContactLifetime = 2.0;

float2 FoamOrigin(uint cascade) {
    const float4 pair = foam.origins[cascade >> 1];
    return (cascade & 1) != 0 ? pair.zw : pair.xy;
}

// Horizontal distance from water at height h above sea level to opaque geometry. Between
// cross-sections it is linear, which is exact for a planar shore; beyond them it extrapolates.
// `run` is the landward shift of the contour per metre of rise: zero on a wall.
float SectionDistance(float4 sections, float h, out float run) {
    const float4 y = foam.contactSections;
    const uint i = h < y.y ? 0 : (h < y.z ? 1 : 2);
    run = (sections[i + 1] - sections[i]) / (y[i + 1] - y[i]);
    return lerp(sections[i], sections[i + 1], (h - y[i]) / (y[i + 1] - y[i]));
}

float SectionDistance(float4 sections, float h) {
    float run;
    return SectionDistance(sections, h, run);
}

struct Shore {
    float distance; // metres, negative inside geometry
    float2 seaward; // unit horizontal normal, zero on a flat field
    float run;      // contour shift per metre of rise
};

bool SampleShore(uint cascade, float2 position, float h, out Shore shore) {
    shore = (Shore)0;
    if (cascade < 2)
        return false;
    const float texel = 1.0 / float(kContactSide);
    const float2 uv = (position - FoamOrigin(cascade)) / kFoamLengths[cascade];
    if (any(uv < texel) || any(uv > 1.0 - texel))
        return false;
    const float3 at = float3(uv, 3 - cascade);
    const float3 dx = float3(texel, 0.0, 0.0), dz = float3(0.0, texel, 0.0);
    shore.distance =
        SectionDistance(contactDistance.SampleLevel(contactSampler, at, 0.0), h, shore.run);
    const float2 gradient = float2(
        SectionDistance(contactDistance.SampleLevel(contactSampler, at + dx, 0.0), h) -
            SectionDistance(contactDistance.SampleLevel(contactSampler, at - dx, 0.0), h),
        SectionDistance(contactDistance.SampleLevel(contactSampler, at + dz, 0.0), h) -
            SectionDistance(contactDistance.SampleLevel(contactSampler, at - dz, 0.0), h));
    const float slope = dot(gradient, gradient);
    shore.seaward = slope > 1e-10 ? gradient * rsqrt(slope) : 0.0;
    return true;
}

// Finite spatial Fourier support and a unit sum of amplitudes make each
// field bounded and band-limited, without a simulation-tile period.
float WorldNoise(float2 p, float2 k, float phase) {
    const float2 perpendicular = float2(-k.y, k.x);
    return 0.53 * sin(kTau * dot(p, k) + phase)
         + 0.29 * sin(kTau * dot(p, 0.73 * perpendicular) + 1.7 * phase)
         + 0.18 * sin(kTau * dot(p, k + 0.61 * perpendicular) - 0.8 * phase);
}

float2 SurfaceDrift(float2 position) {
    if (foam.birth.y == 0.0) return foam.transport.xy;
    const float2 wind = float2(cos(foam.transport.z), sin(foam.transport.z));
    const float2 crosswind = float2(-wind.y, wind.x);
    const float l = dot(position, wind), n = dot(position, crosswind);
    const float time = foam.transport.w / 120.0;
    const float spacing = foam.birth.w;
    const float chi = kTau * frac(n / spacing) +
        0.7 * WorldNoise(float2(l / (4.0 * spacing) - time, n / (5.0 * spacing)), float2(1.0, 0.37), 0.9) +
        0.35 * WorldNoise(float2(l / (9.0 * spacing), n / (3.0 * spacing) + 0.5 * time), float2(-0.42, 0.93), 2.3);
    return foam.transport.xy - foam.birth.y * sin(chi) * crosswind;
}

// Map a world-space surface velocity into material (rest) coordinates.
float2 RestVelocity(float2 velocity, float2x2 deformation, float determinantA) {
    const float norm2 = dot(deformation[0], deformation[0]) + dot(deformation[1], deformation[1]);
    const float sigmaMax = sqrt(0.5 * (norm2 + sqrt(max(0.0, norm2 * norm2
                                                        - 4.0 * determinantA * determinantA))));
    const float sigmaMin = sigmaMax > 0.0 ? abs(determinantA) / sigmaMax : 0.0;
    if (sigmaMin <= 0.15) return 0.0;
    const float2x2 adjugate = float2x2(deformation[1].y, -deformation[0].y,
                                     -deformation[1].x, deformation[0].x);
    const float taper = smoothstep(0.15, 0.30, sigmaMin) / determinantA;
    return mul(adjugate, velocity) * taper;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 cell = id.xy;
    const uint cascade = id.z;
    const float3 grid = float3(FoamOrigin(cascade), kFoamLengths[cascade]);
    uint foamWidth, foamHeight, layers;
    foamSource.GetDimensions(foamWidth, foamHeight, layers);
    float spacing = grid.z / float(foamWidth);
    float2 p = grid.xy + (float2(cell) + 0.5) * spacing;
    float distanceToEye = length(float3(p - foam.camera.xz, foam.camera.y));
    float2x2 deformation = float2x2(1, 0, 0, 1);
    float2 gradient = 0.0;
    float curvature = 0.0, compressionSum = 0.0, reliefSum = 0.0, wavelengthSum = 0.0;
    float elevation = 0.0;
    float2 worldXZ = p;
    for (int c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distanceToEye, foam.camera.w);
        if (fade <= 1e-3) continue;
        const float weight = foam.wave.y * fade;
        const float length = kLengths[c];
        const float3 uv = float3(p / length, c);
        const float lod = max(log2(spacing * foam.wave.x / length), 0.0);
        const float4 derivativesSample = derivatives.SampleLevel(derivativesSampler, uv, lod);
        const float chopWeight = weight * CascadeChoppiness(c, foam.wave.z);
        const float2x2 band = chopWeight * float2x2(derivativesSample.x, derivativesSample.z,
                                                  derivativesSample.z, derivativesSample.y);
        deformation += band;
        // Dimensionless signed curvature: long and short waves at equal
        // steepness no longer face the same inverse-metre cutoff.
        curvature -= weight * derivativesSample.w * sqrt(kMinWavelength[c] * kMaxWavelength[c]) / 6.283185307;
        const float3 displaced = weight * displacement.SampleLevel(displacementSampler, uv, lod).xyz;
        float height = displaced.y;
        elevation += height;
        worldXZ += displaced.xz;
        float compression = max(-band[0][0] - band[1][1], 0.0);
        compressionSum += compression;
        reliefSum += compression * max(height, 0.0);
        wavelengthSum += compression * sqrt(kMinWavelength[c] * kMaxWavelength[c]);
        gradient += weight * slopeData.SampleLevel(slopeSampler, uv, lod);
    }
    // Sum derivatives FIRST: the determinant includes cross-band terms.
    float J = determinant(deformation);
    float compression = clamp(((foam.birth.x) - J) / max((foam.birth.x), 1e-4), 0.0, 1.0);
    const float onset = sqrt(0.03);
    float drive = max(compression - onset, 0.0) / (1.0 - onset);
    float relief = reliefSum / max(compressionSum, 1e-5);
    float entrainment = 2.0 * relief / (relief + 0.5);
    float wavelength = wavelengthSum / max(compressionSum, 1e-5);
    float lifetime = clamp(sqrt(max(wavelength, 0.0) / 32.0), 0.5, 2.0);
    float yieldWeight = lerp(0.6, 1.0, smoothstep(8.0, 32.0, wavelength));
    float source = (foam.birth.z) * drive * drive * entrainment * yieldWeight
        * smoothstep(0.025, foam.wave.w, curvature);
    // Water arriving at opaque geometry breaks against it. The impact zone is the authored
    // contact width; sheltered faces see waves that wrap around the obstacle, and over a gently
    // shoaling bed waves refract until they meet the shore head-on.
    float contactSource = 0.0, boundary = 0.0, backwash = 0.0, contactZone = 0.0;
    Shore shore = (Shore)0;
    if (foam.contact.x > 0.0 && SampleShore(cascade, worldXZ, elevation, shore)) {
        const float amplitude = foam.contact.y;
        float2 heading;
        sincos(foam.contact.z, heading.y, heading.x);
        const float refraction = smoothstep(0.5, 3.0, shore.run);
        const float exposure =
            lerp(lerp(0.2, 1.0, saturate(-dot(heading, shore.seaward))), 1.0, refraction);
        const float energy = amplitude / (amplitude + 0.35);
        // Uprush on a gentle slope spreads the same impact over a wider band.
        const float width = foam.contact.x * (1.0 + 0.25 * clamp(shore.run, 0.0, 8.0));
        if (shore.distance > 0.0) {
            // Swell orbits carry each impact across a band of material cells. Short waves keep
            // churning exposed faces between surges; the arriving crest dominates.
            const float surge = lerp(0.1, 1.0, smoothstep(-0.6, 0.8, elevation / amplitude));
            contactSource = 2.0 * foam.birth.z * energy * exposure * surge
                          * exp(-shore.distance / width);
        }
        boundary = exp(-max(shore.distance, 0.0) / (2.0 * width));
        backwash = foam.contact.w * energy * exposure;
        // Foam left between surges keeps the contact lifetime rather than the open-sea one.
        contactZone = exp(-max(shore.distance, 0.0) / (4.0 * width));
    }
    lifetime = lerp(lifetime, kContactLifetime,
                    max(contactZone, contactSource / max(source + contactSource, 1e-6)));
    float3 tx = float3(deformation[0].x, gradient.x, deformation[1].x);
    float3 tz = float3(deformation[0].y, gradient.y, deformation[1].y);
    float area = max(length(cross(tx, tz)), 0.05);
    // Foam cannot cross into opaque geometry; reflected surge carries it seaward.
    float2 velocity = SurfaceDrift(worldXZ);
    velocity -= boundary * (min(dot(velocity, shore.seaward), 0.0) - backwash) * shore.seaward;
    foamVelocity[id] = RestVelocity(velocity, deformation, J);
    foamSource[id] = float4(source + contactSource, area, lifetime, compression);
}
