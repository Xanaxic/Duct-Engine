// Coupled determinant, curvature, relief, and area from ocean_fft_plan_foam_source.comp.
#include "ocean_common.hlsli"
struct FoamConstants { float4 origins[4]; float4 camera, wave, birth; };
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
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 cell = id.xy;
    const uint cascade = id.z;
    const float3 grid = float3(foam.origins[cascade].xy, kFoamLengths[cascade]);
    float spacing = grid.z / float((foam.wave.x));
    float2 p = grid.xy + (float2(cell) + 0.5) * spacing;
    float distanceToEye = length(float3(p - foam.camera.xz, foam.camera.y));
    float2x2 deformation = float2x2(1, 0, 0, 1);
    float2 gradient = 0.0;
    float curvature = 0.0, compressionSum = 0.0, reliefSum = 0.0, wavelengthSum = 0.0;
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
        float height = weight * displacement.SampleLevel(displacementSampler, uv, lod).y;
        float compression = max(-band[0][0] - band[1][1], 0.0);
        compressionSum += compression;
        reliefSum += compression * max(height, 0.0);
        wavelengthSum += compression * sqrt(kMinWavelength[c] * kMaxWavelength[c]);
        gradient += weight * slopeData.SampleLevel(slopeSampler, uv, lod);
    }
    // Sum derivatives FIRST: the determinant includes cross-band terms.
    float J = determinant(deformation);
    float compression = clamp(((foam.birth.x) - J) / max((foam.birth.x), 1e-4), 0.0, 1.0);
    float onset = sqrt(clamp((foam.birth.y), 0.0, 0.99));
    float drive = max(compression - onset, 0.0) / (1.0 - onset);
    float relief = reliefSum / max(compressionSum, 1e-5);
    float entrainment = 2.0 * relief / (relief + 0.5);
    float wavelength = wavelengthSum / max(compressionSum, 1e-5);
    float lifetime = clamp(sqrt(max(wavelength, 0.0) / 32.0), 0.5, 2.0);
    float yieldWeight = lerp(0.6, 1.0, smoothstep(8.0, 32.0, wavelength));
    float source = (foam.birth.z) * drive * drive * entrainment * yieldWeight
        * smoothstep((foam.birth.w), (foam.wave.w), curvature);
    float3 tx = float3(deformation[0].x, gradient.x, deformation[1].x);
    float3 tz = float3(deformation[0].y, gradient.y, deformation[1].y);
    float area = max(length(cross(tx, tz)), 0.05);
    foamSource[id] = float4(source, area, lifetime, compression);
}
