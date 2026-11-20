cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
#ifdef DUCT_CLUSTERED_LIGHTS
    uint4 lightGrid;
    uint4 lightExtent;
    float4 lightDepth;
    float4 lightViewDepth;
#endif
};

#ifdef DUCT_CLUSTERED_LIGHTS
StructuredBuffer<uint> lightTable : register(t5, space0);
#endif

#include "material_uniforms.hlsli"

Texture2D albedoTexture : register(t1, space1);
SamplerState albedoSampler : register(s1, space1);
Texture2D normalTexture : register(t2, space1);
SamplerState normalSampler : register(s2, space1);
Texture2D metallicRoughnessTexture : register(t3, space1);
SamplerState metallicRoughnessSampler : register(s3, space1);
Texture2D emissiveTexture : register(t4, space1);
SamplerState emissiveSampler : register(s4, space1);
Texture2D occlusionTexture : register(t5, space1);
SamplerState occlusionSampler : register(s5, space1);

cbuffer EnvironmentUniforms : register(b0, space2) {
    float4 environmentParams;
#ifdef DUCT_LOCAL_REFLECTIONS
    float4 probeBoxMinBlend[8];
    float4 probeBoxMaxLod[8];
    float4 probeCapturePriority[8];
#endif
};

TextureCube environmentCubemap : register(t1, space2);
SamplerState environmentCubemapSampler : register(s1, space2);
TextureCube irradianceCubemap : register(t2, space2);
SamplerState irradianceSampler : register(s2, space2);
TextureCube prefilterCubemap : register(t3, space2);
SamplerState prefilterSampler : register(s3, space2);
Texture2D brdfLutTexture : register(t4, space2);
SamplerState brdfLutSampler : register(s4, space2);

static const float kPi = 3.14159265359;
static const float kEpsilon = 0.0001;
static const float kVectorEpsilon = 0.000001;
static const float kMinRoughness = 0.045;
static const float kAlphaModeMask = 1.0;

float DistributionGGX(float3 normal, float3 halfVector, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float nDotH = max(dot(normal, halfVector), 0.0);
    const float nDotH2 = nDotH * nDotH;
    const float denom = nDotH2 * (a2 - 1.0) + 1.0;
    return a2 / max(kPi * denom * denom, kEpsilon);
}

float GeometrySchlickGGX(float nDotV, float roughness) {
    const float r = roughness + 1.0;
    const float k = (r * r) / 8.0;
    return nDotV / max(nDotV * (1.0 - k) + k, kEpsilon);
}

float GeometrySmith(float3 normal, float3 viewDir, float3 lightDir, float roughness) {
    const float nDotV = max(dot(normal, viewDir), 0.0);
    const float nDotL = max(dot(normal, lightDir), 0.0);
    const float ggxV = GeometrySchlickGGX(nDotV, roughness);
    const float ggxL = GeometrySchlickGGX(nDotL, roughness);
    return ggxV * ggxL;
}

float3 FresnelSchlick(float cosTheta, float3 f0) {
    return f0 + (1.0.xxx - f0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 FresnelSchlickRoughness(float cosTheta, float3 f0, float roughness) {
    return f0 + (max((1.0 - roughness).xxx, f0) - f0) * pow(saturate(1.0 - cosTheta), 5.0);
}

struct PixelInput {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 worldTangent : TEXCOORD3;
    float3 worldBitangent : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
    float4 color : COLOR0;
#ifdef DUCT_LIGHTMAP
    float2 lightmapUv : TEXCOORD6;
    nointerpolation float lightmapValid : TEXCOORD7;
#endif
};

float2 TransformUv(PixelInput input, uint slot) {
    float3 uv = float3(textureUvRows[slot * 2].w > 0.5 ? input.uv1 : input.uv, 1.0);
    return float2(dot(textureUvRows[slot * 2].xyz, uv),
                  dot(textureUvRows[slot * 2 + 1].xyz, uv));
}


#ifdef DUCT_LOCAL_REFLECTIONS
TextureCube reflectionProbe0 : register(t5, space2);
SamplerState reflectionProbeSampler0 : register(s5, space2);
TextureCube reflectionProbe1 : register(t6, space2);
SamplerState reflectionProbeSampler1 : register(s6, space2);
TextureCube reflectionProbe2 : register(t7, space2);
SamplerState reflectionProbeSampler2 : register(s7, space2);
TextureCube reflectionProbe3 : register(t8, space2);
SamplerState reflectionProbeSampler3 : register(s8, space2);
TextureCube reflectionProbe4 : register(t9, space2);
SamplerState reflectionProbeSampler4 : register(s9, space2);
TextureCube reflectionProbe5 : register(t10, space2);
SamplerState reflectionProbeSampler5 : register(s10, space2);
TextureCube reflectionProbe6 : register(t11, space2);
SamplerState reflectionProbeSampler6 : register(s11, space2);
TextureCube reflectionProbe7 : register(t12, space2);
SamplerState reflectionProbeSampler7 : register(s12, space2);
float3 SampleReflectionProbe(int slot, float3 ray, float lod) {
    switch (slot) {
    case 0: return reflectionProbe0.SampleLevel(reflectionProbeSampler0, ray, lod).rgb;
    case 1: return reflectionProbe1.SampleLevel(reflectionProbeSampler1, ray, lod).rgb;
    case 2: return reflectionProbe2.SampleLevel(reflectionProbeSampler2, ray, lod).rgb;
    case 3: return reflectionProbe3.SampleLevel(reflectionProbeSampler3, ray, lod).rgb;
    case 4: return reflectionProbe4.SampleLevel(reflectionProbeSampler4, ray, lod).rgb;
    case 5: return reflectionProbe5.SampleLevel(reflectionProbeSampler5, ray, lod).rgb;
    case 6: return reflectionProbe6.SampleLevel(reflectionProbeSampler6, ray, lod).rgb;
    case 7: return reflectionProbe7.SampleLevel(reflectionProbeSampler7, ray, lod).rgb;
    }
    return float3(0.0, 0.0, 0.0);
}
#define DUCT_PROBE_MIN(i) probeBoxMinBlend[i]
#define DUCT_PROBE_MAX(i) probeBoxMaxLod[i]
#define DUCT_PROBE_CAPTURE(i) probeCapturePriority[i]
#define DUCT_PROBE_PRIORITY(i) asint(probeCapturePriority[i].w)
#define DUCT_PROBE_GLOBAL_AVAILABLE (environmentParams.w > 0.0)
#define DUCT_PROBE_MASK uint(environmentParams.y)
#define DUCT_PROBE_COUNT int(environmentParams.z)
#define DUCT_PROBE_SAMPLE(slot, ray, lod) SampleReflectionProbe(slot, ray, lod)
#endif

#include "irradiance_volume.hlsli"
#ifdef DUCT_LIGHTMAP
Texture2D lightmapAtlas : register(t6, space0);
SamplerState lightmapSampler : register(s6, space0);
#endif

#define DUCT_INDIRECT_FLOAT3 float3
#define DUCT_INDIRECT_IRRADIANCE(n) irradianceCubemap.Sample(irradianceSampler, n).rgb
#define DUCT_INDIRECT_SPECULAR(r, lod) prefilterCubemap.SampleLevel(prefilterSampler, r, lod).rgb
#include "../common/indirect_lighting.inc"

#ifdef DUCT_CSM
#include "shadow_sampling.hlsl"
#endif


float3 EvaluateDirectLight(float3 normal, float3 viewDir, float3 lightDir, float nDotV,
                         float3 albedo, float3 f0, float metallic, float roughness,
                         float3 lightColor, float irradiance) {
    float nDotL = max(dot(normal, lightDir), 0.0);
    float3 halfVectorRaw = viewDir + lightDir;
    float halfLengthSq = dot(halfVectorRaw, halfVectorRaw);
    if (nDotL <= 0.0 || nDotV <= 0.0 || halfLengthSq <= kVectorEpsilon) {
        return 0.0.xxx;
    }
    float3 halfVector = halfVectorRaw * rsqrt(halfLengthSq);
    float hDotV = max(dot(halfVector, viewDir), 0.0);
    float d = DistributionGGX(normal, halfVector, roughness);
    float g = GeometrySmith(normal, viewDir, lightDir, roughness);
    float3 f = FresnelSchlick(hDotV, f0);
    float3 specular = (d * g * f) / max(4.0 * nDotV * nDotL, kEpsilon);
    float3 diffuse = (1.0.xxx - f) * (1.0 - metallic) * albedo / kPi;
    return (diffuse + specular) * lightColor * irradiance * nDotL;
}

#ifdef DUCT_CLUSTERED_LIGHTS
#define DUCT_FRAME(name) name
#include "local_light_shading.inc"
#endif

float4 main(PixelInput input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 {
    const float4 albedoSample = albedoTexture.Sample(albedoSampler, TransformUv(input, 0));
    const float3 albedo = albedoSample.rgb * baseColorFactor.rgb * input.color.rgb;
    const float alpha = albedoSample.a * baseColorFactor.a * input.color.a;
    if (abs(alphaParams.y - kAlphaModeMask) < 0.5) {
        clip(alpha - alphaParams.x);
    }

    float3 normalSample = normalTexture.Sample(normalSampler, TransformUv(input, 1)).xyz * 2.0 - 1.0;
    if (metallicRoughnessPadding.w > 0.5) {
        normalSample.z = sqrt(max(0.0, 1.0 - dot(normalSample.xy, normalSample.xy)));
    }
    normalSample.xy *= emissiveAndNormalScale.w;
    normalSample = normalize(normalSample);

    float3 geometricNormal = normalize(input.worldNormal);
    const float3x3 tbn =
        float3x3(normalize(input.worldTangent), normalize(input.worldBitangent),
                 geometricNormal);
    float3 normal = normalize(mul(normalSample, tbn));
    if (!isFrontFace) {
        normal = -normal;
        geometricNormal = -geometricNormal;
    }

    const float4 mr = metallicRoughnessTexture.Sample(metallicRoughnessSampler, TransformUv(input, 2));
    const float metallic = saturate(mr.b * metallicRoughnessPadding.x);
    const float roughness = clamp(mr.g * metallicRoughnessPadding.y, kMinRoughness, 1.0);

    const float3 emissiveSample = emissiveTexture.Sample(emissiveSampler, TransformUv(input, 3)).rgb;
    const float3 emissive = emissiveSample * emissiveAndNormalScale.rgb;

    const float3 viewVector = cameraPosition.xyz - input.worldPosition;
    const float3 lightVector = lightDirectionIntensity.xyz;
    const float viewLengthSq = dot(viewVector, viewVector);
    const float lightLengthSq = dot(lightVector, lightVector);
    const float3 viewDir = viewVector * rsqrt(max(viewLengthSq, kVectorEpsilon));
    const float3 lightDir = lightVector * rsqrt(max(lightLengthSq, kVectorEpsilon));
    const float3 lightColor = max(lightColorAmbient.rgb, 0.0.xxx);
    const float lightIntensity = max(lightDirectionIntensity.w, 0.0);
    const float ambientStrength = max(lightColorAmbient.w, 0.0);

    const float nDotV = max(dot(normal, viewDir), 0.0);
    const float3 f0 = lerp(0.04.xxx, albedo, metallic);
    float3 direct = 0.0.xxx;
    if (viewLengthSq > kVectorEpsilon && lightLengthSq > kVectorEpsilon && lightIntensity > 0.0) {
        direct = EvaluateDirectLight(normal, viewDir, lightDir, nDotV, albedo, f0, metallic,
                                     roughness, lightColor, lightIntensity);
    }

    float3 ambient = albedo * ambientStrength;
    // Interpolated/normal-mapped normals can face past the view at grazing angles.
    // Keep IBL active there; switching to flat ambient introduces a black seam.
    const bool volumeDiffuse = IsInsideIrradianceVolume(input.worldPosition);
#ifdef DUCT_LIGHTMAP
    const bool validLightmap = input.lightmapValid > 0.5;
    if (environmentFlags.x != 0u || volumeDiffuse || validLightmap) {
#else
    if (environmentFlags.x != 0u || volumeDiffuse) {
#endif
        const float3 f = FresnelSchlickRoughness(nDotV, f0, roughness);
        const float3 kD = (1.0.xxx - f) * (1.0 - metallic);
        const IndirectLightingSample indirect = QueryIndirectLighting(
            input.worldPosition, geometricNormal, normal, reflect(-viewDir, normal), viewDir, roughness,
            environmentParams.x, environmentFlags.x != 0u, environmentFlags.z != 0u);
        const float2 brdf = brdfLutTexture.Sample(brdfLutSampler, float2(nDotV, roughness)).rg;
        const float3 specular = indirect.specularRadiance * (f * brdf.x + brdf.y);
        ambient = indirect.coverage > 0.0
                    ? kD * indirect.irradiance * albedo / kPi
                    : albedo * ambientStrength;
#ifdef DUCT_LIGHTMAP
        if (validLightmap)
            ambient = kD * lightmapAtlas.SampleLevel(lightmapSampler, input.lightmapUv, 0.0).rgb *
                      albedo / kPi;
#endif
        ambient += specular;
    }

    const float occlusion = lerp(1.0, occlusionTexture.Sample(occlusionSampler, TransformUv(input, 4)).r, metallicRoughnessPadding.z);
    #ifdef DUCT_CSM
    direct *= SampleShadowCSM(input.worldPosition, geometricNormal, lightDir);
#endif
#ifdef DUCT_CLUSTERED_LIGHTS
#ifdef DUCT_LIGHTMAP
    if (viewLengthSq > kVectorEpsilon && nDotV > 0.0 && lightGrid.w != 0u) {
#else
    if (viewLengthSq > kVectorEpsilon && nDotV > 0.0) {
#endif
        direct += SumLocalLights(input.position.xy, input.worldPosition, normal, viewDir,
                                 nDotV, albedo, f0, metallic, roughness);
    }
#endif
    const float3 color = ComposeIndirectLighting(ambient, occlusion, direct, emissive,
                                                 environmentFlags.y);
    if (environmentFlags.z != 0u && alphaParams.y < 1.5) {
        const float sign = isFrontFace ? 1.0 : -1.0;
        return float4(max(color, 0.0.xxx), sign * length(input.worldPosition - cameraPosition.xyz));
    }
    return float4(max(color, 0.0.xxx), alpha);
}
