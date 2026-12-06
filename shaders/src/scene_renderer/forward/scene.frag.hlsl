#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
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
#define MEDIUM_F4 float4
#define MEDIUM_U4 uint4
#include "../fog/camera_medium_frame.inc"
#undef MEDIUM_F4
#undef MEDIUM_U4
};

#ifdef DUCT_CLUSTERED_LIGHTS
#ifdef __spirv__
[[vk::binding(5, 0)]]
#endif
StructuredBuffer<uint> lightTable : register(t5, space0);
#endif

#include "../shared/scene_material.hlsli"

#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
Texture2D gtaoTexture : register(t7, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
SamplerState gtaoSampler : register(s7, space0);
#ifdef DUCT_FROXEL_MEDIUM
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> integratedFog : register(t8, space0);
#else
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t8, space0);
#endif
#ifdef __spirv__
[[vk::binding(8, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneViewNormalSampler : register(s8, space0);

#define MEDIUM_F2 float2
#define MEDIUM_F3 float3
#define MEDIUM_F4 float4
#define MEDIUM_FIELD(name) name
#define MEDIUM_UNPROJECT(v) mul(inverseViewProjection, v)
#define MEDIUM_LERP lerp
#define MEDIUM_SAMPLE_L(uv) gtaoTexture.SampleLevel(gtaoSampler, uv, 0).rgb
#ifdef DUCT_FROXEL_MEDIUM
#define MEDIUM_SAMPLE_FOG(uvw) integratedFog.SampleLevel(sceneViewNormalSampler, uvw, 0)
#else
#define MEDIUM_SAMPLE_TAU(uv) sceneViewNormal.SampleLevel(sceneViewNormalSampler, uv, 0).rgb
#endif
#include "../fog/camera_medium.inc"


#ifdef __spirv__
[[vk::binding(0, 2)]]
#endif
cbuffer EnvironmentUniforms : register(b0, space2) {
    float4 environmentParams;
#ifdef DUCT_LOCAL_REFLECTIONS
    float4 probeBoxMinBlend[8];
    float4 probeBoxMaxLod[8];
    float4 probeCapturePriority[8];
#endif
};

#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
TextureCube environmentCubemap : register(t1, space2);
#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
SamplerState environmentCubemapSampler : register(s1, space2);
#ifdef __spirv__
[[vk::binding(2, 2), vk::combinedImageSampler]]
#endif
TextureCube irradianceCubemap : register(t2, space2);
#ifdef __spirv__
[[vk::binding(2, 2), vk::combinedImageSampler]]
#endif
SamplerState irradianceSampler : register(s2, space2);
#ifdef __spirv__
[[vk::binding(3, 2), vk::combinedImageSampler]]
#endif
TextureCube prefilterCubemap : register(t3, space2);
#ifdef __spirv__
[[vk::binding(3, 2), vk::combinedImageSampler]]
#endif
SamplerState prefilterSampler : register(s3, space2);
#ifdef __spirv__
[[vk::binding(4, 2), vk::combinedImageSampler]]
#endif
Texture2D brdfLutTexture : register(t4, space2);
#ifdef __spirv__
[[vk::binding(4, 2), vk::combinedImageSampler]]
#endif
SamplerState brdfLutSampler : register(s4, space2);

float2 EnvironmentLutSize() {
    uint width, height;
    brdfLutTexture.GetDimensions(width, height);
    return float2(width, height);
}

float4 SampleEnvironmentLut(float2 uv) {
    return brdfLutTexture.SampleLevel(brdfLutSampler, uv, 0.0);
}

float2 SampleBrdfLut(float2 uv) {
    float2 atlas = EnvironmentLutSize();
    float2 size = atlas - float2(128.0, 64.0);
    return SampleEnvironmentLut(clamp(uv * size, 0.5, size - 0.5) / atlas).rg;
}

static const float kPi = 3.14159265359;
static const float kEpsilon = 0.0001;
static const float kVectorEpsilon = 0.000001;
static const float kMinRoughness = 0.045;

float DistributionGGX(float3 normal, float3 halfVector, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float nDotH = max(dot(normal, halfVector), 0.0);
    const float nDotH2 = nDotH * nDotH;
    const float denom = nDotH2 * (a2 - 1.0) + 1.0;
    return a2 / max(kPi * denom * denom, 1e-12);
}

float GeometrySchlickGGX(float nDotV, float roughness) {
    const float r = roughness + 1.0;
    const float k = (r * r) / 8.0;
    return nDotV / max(nDotV * (1.0 - k) + k, kEpsilon);
}

float GeometrySmith(float nDotV, float nDotL, float roughness) {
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

#define DUCT_MATERIAL_SELECTOR
#include "../shared/scene_vertex_output.hlsli"



#ifdef DUCT_LOCAL_REFLECTIONS
#ifdef __spirv__
[[vk::binding(5, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe0 : register(t5, space2);
#ifdef __spirv__
[[vk::binding(5, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler0 : register(s5, space2);
#ifdef __spirv__
[[vk::binding(6, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe1 : register(t6, space2);
#ifdef __spirv__
[[vk::binding(6, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler1 : register(s6, space2);
#ifdef __spirv__
[[vk::binding(7, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe2 : register(t7, space2);
#ifdef __spirv__
[[vk::binding(7, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler2 : register(s7, space2);
#ifdef __spirv__
[[vk::binding(8, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe3 : register(t8, space2);
#ifdef __spirv__
[[vk::binding(8, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler3 : register(s8, space2);
#ifdef __spirv__
[[vk::binding(9, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe4 : register(t9, space2);
#ifdef __spirv__
[[vk::binding(9, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler4 : register(s9, space2);
#ifdef __spirv__
[[vk::binding(10, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe5 : register(t10, space2);
#ifdef __spirv__
[[vk::binding(10, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler5 : register(s10, space2);
#ifdef __spirv__
[[vk::binding(11, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe6 : register(t11, space2);
#ifdef __spirv__
[[vk::binding(11, 2), vk::combinedImageSampler]]
#endif
SamplerState reflectionProbeSampler6 : register(s11, space2);
#ifdef __spirv__
[[vk::binding(12, 2), vk::combinedImageSampler]]
#endif
TextureCube reflectionProbe7 : register(t12, space2);
#ifdef __spirv__
[[vk::binding(12, 2), vk::combinedImageSampler]]
#endif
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

#define DUCT_FRAME_IRRADIANCE
#include "../probes/irradiance_volume.hlsli"
#ifdef DUCT_LIGHTMAP
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> lightmapAtlas : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState lightmapSampler : register(s6, space0);
#define DUCT_LM_F2 float2
#define DUCT_LM_F3 float3
#define DUCT_LM_U4 uint4
#include "../../common/lightmap_address.inc"
#undef DUCT_LM_F2
#undef DUCT_LM_F3
#undef DUCT_LM_U4
#endif

#define DUCT_INDIRECT_FLOAT3 float3
#define DUCT_INDIRECT_IRRADIANCE(n) irradianceCubemap.Sample(irradianceSampler, n).rgb
#define DUCT_INDIRECT_SPECULAR(r, lod) prefilterCubemap.SampleLevel(prefilterSampler, r, lod).rgb
#include "../../common/indirect_lighting.inc"

#ifdef DUCT_CSM
#include "../shadows/shadow_sampling.hlsl"
#endif


float3 EvaluateDirectLight(float3 normal, float3 viewDir, float3 lightDir, float nDotV,
                         float3 albedo, float3 f0, float metallic, float roughness,
                         float3 lightColor, float irradiance) {
    float nDotL = max(dot(normal, lightDir), 0.0);
    float3 halfVectorRaw = viewDir + lightDir;
    float halfLengthSq = dot(halfVectorRaw, halfVectorRaw);
    if (nDotL <= 0.0 || halfLengthSq <= kVectorEpsilon) {
        return 0.0.xxx;
    }
    float3 halfVector = halfVectorRaw * rsqrt(halfLengthSq);
    float hDotV = max(dot(halfVector, viewDir), 0.0);
    float d = DistributionGGX(normal, halfVector, roughness);
    float g = GeometrySmith(nDotV, nDotL, roughness);
    float3 f = FresnelSchlick(hDotV, f0);
    float3 specular = (d * g * f) / max(4.0 * nDotV * nDotL, kEpsilon);
    float3 diffuse = (1.0.xxx - f) * (1.0 - metallic) * albedo / kPi;
    return (diffuse + specular) * lightColor * irradiance * nDotL;
}

#ifdef DUCT_CLUSTERED_LIGHTS
#define DUCT_FRAME(name) name
#include "../local_lighting/local_light_shading.inc"
#endif

#include "../shared/opaque_water_receiver.hlsli"

#ifdef DUCT_OCEAN_TRANSPARENT
#include "../ocean/ocean_transparent.hlsli"
#endif
float4 main(VertexOutput input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 {
    const MaterialUvGradients gradients = ComputeMaterialUvGradients(input.uv, input.uv1);
    const uint bank = input.materialSelector >> 31u;
    const GpuMaterial material = MaterialRecords[input.materialSelector & 0x7fffffffu];
    const float4 albedoSample = SampleMaterial(material, bank, 0u, input.uv, input.uv1, gradients);
    const float3 albedo = albedoSample.rgb * material.baseColorFactor.rgb * input.color.rgb;
    const float alpha = MaterialBaseAlpha(material, albedoSample.a, input.color.a);
    if (MaterialAlphaRejected(material, alpha)) {
        discard;
    }
#ifndef DUCT_FROXEL_MEDIUM
    if ((environmentFlags.w & 1u) != 0u && material.alphaParams.y < 1.5 &&
        input.position.z >= 65534.0 / 65535.0) {
        if (sceneViewNormal.Load(int3(int2(input.position.xy), 0)).a < 0.5)
            discard;
    }
#endif

    float3 normalSample = SampleMaterial(material, bank, 1u, input.uv, input.uv1, gradients).xyz * 2.0 - 1.0;
    if (material.metallicRoughnessPadding.w > 0.5) {
        normalSample.z = sqrt(max(0.0, 1.0 - dot(normalSample.xy, normalSample.xy)));
    }
    normalSample.xy *= material.emissiveAndNormalScale.w;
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

    const float4 mr = SampleMaterial(material, bank, 2u, input.uv, input.uv1, gradients);
    const float metallic = saturate(mr.b * material.metallicRoughnessPadding.x);
    const float roughness = clamp(mr.g * material.metallicRoughnessPadding.y, kMinRoughness, 1.0);

    const float3 emissiveSample = SampleMaterial(material, bank, 3u, input.uv, input.uv1, gradients).rgb;
    const float3 emissive = emissiveSample * material.emissiveAndNormalScale.rgb;

    const float3 viewVector = cameraPosition.xyz - input.worldPosition;
    const float3 lightVector = lightDirectionIntensity.xyz;
    const float viewLengthSq = dot(viewVector, viewVector);
    const float lightLengthSq = dot(lightVector, lightVector);
    const float3 viewDir = viewVector * rsqrt(max(viewLengthSq, kVectorEpsilon));
    const float3 lightDir = lightVector * rsqrt(max(lightLengthSq, kVectorEpsilon));
    const float3 lightColor = max(lightColorAmbient.rgb, 0.0.xxx);
    const float lightIntensity = max(lightDirectionIntensity.w, 0.0);
    const float ambientStrength = max(lightColorAmbient.w, 0.0);

    const float nDotV = max(abs(dot(normal, viewDir)), 1e-4);
    const float3 f0 = lerp(0.04.xxx, albedo, metallic);
    float solarVisibility=1;
    float3 direct = 0.0.xxx;
    if (viewLengthSq > kVectorEpsilon && lightLengthSq > kVectorEpsilon && lightIntensity > 0.0) {
        direct = EvaluateDirectLight(normal, viewDir, lightDir, nDotV, albedo, f0, metallic,
                                     roughness, lightColor, lightIntensity);
    }

    float3 indirectDiffuse = albedo * ambientStrength;
    float3 indirectSpecular = 0.0;
    // Interpolated/normal-mapped normals can face past the view at grazing angles.
    // Keep IBL active there; switching to flat ambient introduces a black seam.
    const bool volumeDiffuse = IsInsideIrradianceVolume(input.worldPosition);
#ifdef DUCT_LIGHTMAP
    bool hasBakedSurface = false;
    float3 uvL0 = 0.0;
    float4 L0 = 0.0;
    if (input.lightmapPageGrid.w != 0u && isFrontFace) {
        uint width, height, layers;
        lightmapAtlas.GetDimensions(width, height, layers);
        uvL0 = LightmapPlaneAddress(input.lightmapUv, input.lightmapPageGrid, float2(width, height));
        L0 = lightmapAtlas.SampleLevel(lightmapSampler, uvL0, 0.0);
        hasBakedSurface = HasBakedLightmapSurface(L0.a);
    }
    if (environmentFlags.x != 0u || volumeDiffuse || hasBakedSurface) {
#else
    if (environmentFlags.x != 0u || volumeDiffuse) {
#endif
        const float3 f = FresnelSchlickRoughness(nDotV, f0, roughness);
        const float3 kD = (1.0.xxx - f) * (1.0 - metallic);
        const IndirectLightingSample indirect = QueryIndirectLighting(
            input.worldPosition, geometricNormal, normal, reflect(-viewDir, normal), viewDir, roughness,
            environmentParams.x, environmentFlags.x != 0u);
        const float2 brdf = SampleBrdfLut(float2(nDotV, roughness));
        indirectSpecular = indirect.specularRadiance * (f * brdf.x + brdf.y);
        indirectDiffuse = indirect.coverage > 0.0
                    ? kD * indirect.irradiance * albedo / kPi
                    : albedo * ambientStrength;
#ifdef DUCT_LIGHTMAP
        if (hasBakedSurface) {
            const float3 uvL1 = uvL0 + float3(0.0, 0.0, 1.0);
            const float3 L1 = lightmapAtlas.SampleLevel(lightmapSampler, uvL1, 0.0).rgb;
            indirectDiffuse = EvaluateBakedLightmapDiffuse(
                L0.rgb, L1, L0.a, geometricNormal, normal, kD, albedo, kPi);
        }
#endif
    }

    const float materialAO = lerp(1.0, SampleMaterial(material, bank, 4u, input.uv, input.uv1, gradients).r, material.metallicRoughnessPadding.z);
    float aoOnly = materialAO;
    float indirectOcclusion = materialAO;
    float3 ambient = indirectDiffuse + indirectSpecular;
#ifndef DUCT_FROXEL_MEDIUM
    if ((environmentFlags.w & 2u) != 0u && material.alphaParams.y < 1.5) {
        const float gtao = gtaoTexture.Load(int3(int2(input.position.xy), 0)).r;
        aoOnly = min(materialAO, gtao);
        ambient = ApplyScreenSpaceOcclusion(indirectDiffuse, indirectSpecular, albedo, aoOnly,
                                            nDotV, roughness);
        indirectOcclusion = 1.0;
    }
#endif
#ifdef DUCT_CSM
    // The directional shadow only attenuates this term; local lights are added below.
    [branch]
    if (any(direct != 0.0)) {
        float csm;
        // Below the still water of a caustic view, the sun arrives along its refraction. The
        // water reads this visibility back for both the sun it removes and its caustics.
        [branch]
        if (underwaterSun.w != 0.0 && material.alphaParams.y < 1.5 &&
            input.worldPosition.y < underwaterSun.x) {
            const uint2 texel = uint2(input.position.xy);
            const float noise =
                float(ShadowNoiseBits(texel.x * 1973u + texel.y * 9277u + shadowFlags.w * 26699u) &
                      0xffffu) / 65536.0;
            csm = WaterReceiverVisibility(UnderwaterSunVisibility(input.worldPosition,
                                                                  geometricNormal, lightDir,
                                                                  input.position.xy),
                                          noise);
        } else {
            csm = SampleShadowCSM(input.worldPosition, geometricNormal, lightDir,
                                  input.position.xy);
            if ((environmentFlags.w & 4u) != 0u && material.alphaParams.y < 1.5)
                csm = min(csm, gtaoTexture.Load(int3(int2(input.position.xy), 0)).g);
        }
        direct *= csm;
        solarVisibility=csm;
    }
#endif
#ifdef DUCT_CLUSTERED_LIGHTS
    if (viewLengthSq > kVectorEpsilon && lightGrid.w != 0u) {
        direct += SumLocalLights(input.position.xy, input.worldPosition, normal,
#ifdef DUCT_CSM
                                 geometricNormal,
#endif
                                 viewDir,
                                 nDotV, albedo, f0, metallic, roughness,
#ifdef DUCT_LIGHTMAP
                                 hasBakedSurface);
#else
                                 false);
#endif
    }
#endif
    float3 color = ComposeIndirectLighting(ambient, indirectOcclusion, aoOnly, direct, emissive,
                                                 environmentFlags.y);
#ifdef DUCT_OCEAN_TRANSPARENT
    color=TransparentWaterRadiance(color,input.position,input.worldPosition);
#else
    if (material.alphaParams.y >= 1.5 && (mediumFlags.x | mediumFlags.y) != 0u)
        color = ApplyTransparentMedium(color, input.position.xy, input.worldPosition);
#endif
    float outputAlpha=alpha;
    if ((environmentFlags.w & 8u) && material.alphaParams.y<1.5) {
        // Carry diffuse response only: neither specular highlights, emission nor local
        // lights are a source of refracted sunlight. Indirect-only has no solar term.
        // Water removes this pixel's sun as shadowed here and applies its own visibility.
        float3 response=albedo*(1-f0)*(1-metallic);
        outputAlpha=PackWaterReceiver(environmentFlags.y==2u?0:response, solarVisibility);
    }
    return float4(max(color, 0.0.xxx), outputAlpha);
}
