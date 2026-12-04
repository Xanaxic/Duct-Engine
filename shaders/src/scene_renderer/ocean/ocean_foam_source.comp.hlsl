// Coupled determinant, curvature, relief, and area from ocean_fft_plan_foam_source.comp.
#include "ocean_common.hlsli"
struct FoamConstants { float4 origins[4]; float4 camera, wave, birth, transport; };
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

// Finite spatial Fourier support and a unit sum of amplitudes make each
// field bounded and band-limited, without a simulation-tile period.
float WorldNoise(float2 p, float2 k, float phase) {
    const float2 perpendicular = float2(-k.y, k.x);
    return 0.53 * sin(kTau * dot(p, k) + phase)
         + 0.29 * sin(kTau * dot(p, 0.73 * perpendicular) + 1.7 * phase)
         + 0.18 * sin(kTau * dot(p, k + 0.61 * perpendicular) - 0.8 * phase);
}

float2 RestVelocity(float2 position, float2x2 deformation, float determinantA) {
    const float norm2 = dot(deformation[0], deformation[0]) + dot(deformation[1], deformation[1]);
    const float sigmaMax = sqrt(0.5 * (norm2 + sqrt(max(0.0, norm2 * norm2
                                                        - 4.0 * determinantA * determinantA))));
    const float sigmaMin = sigmaMax > 0.0 ? abs(determinantA) / sigmaMax : 0.0;
    if (sigmaMin <= 0.15) return 0.0;
    const float2x2 adjugate = float2x2(deformation[1].y, -deformation[0].y,
                                     -deformation[1].x, deformation[0].x);
    const float taper = smoothstep(0.15, 0.30, sigmaMin) / determinantA;
    if (foam.birth.y == 0.0) return mul(adjugate, foam.transport.xy) * taper;
    const float2 wind = float2(cos(foam.transport.z), sin(foam.transport.z));
    const float2 crosswind = float2(-wind.y, wind.x);
    const float l = dot(position, wind), n = dot(position, crosswind);
    const float time = foam.transport.w / 120.0;
    const float spacing = foam.birth.w;
    const float chi = kTau * frac(n / spacing) +
        0.7 * WorldNoise(float2(l / (4.0 * spacing) - time, n / (5.0 * spacing)), float2(1.0, 0.37), 0.9) +
        0.35 * WorldNoise(float2(l / (9.0 * spacing), n / (3.0 * spacing) + 0.5 * time), float2(-0.42, 0.93), 2.3);
    const float2 u = foam.transport.xy - foam.birth.y * sin(chi) * crosswind;
    return mul(adjugate, u) * taper;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 cell = id.xy;
    const uint cascade = id.z;
    const float3 grid = float3(foam.origins[cascade].xy, kFoamLengths[cascade]);
    uint foamWidth, foamHeight, layers;
    foamSource.GetDimensions(foamWidth, foamHeight, layers);
    float spacing = grid.z / float(foamWidth);
    float2 p = grid.xy + (float2(cell) + 0.5) * spacing;
    float distanceToEye = length(float3(p - foam.camera.xz, foam.camera.y));
    float2x2 deformation = float2x2(1, 0, 0, 1);
    float2 gradient = 0.0;
    float curvature = 0.0, compressionSum = 0.0, reliefSum = 0.0, wavelengthSum = 0.0;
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
    float3 tx = float3(deformation[0].x, gradient.x, deformation[1].x);
    float3 tz = float3(deformation[0].y, gradient.y, deformation[1].y);
    float area = max(length(cross(tx, tz)), 0.05);
    foamVelocity[id] = RestVelocity(worldXZ, deformation, J);
    foamSource[id] = float4(source, area, lifetime, compression);
}
