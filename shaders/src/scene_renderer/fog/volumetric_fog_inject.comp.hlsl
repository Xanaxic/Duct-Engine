#include "volumetric_fog_uniforms.hlsli"
#include "volumetric_fog_irradiance.hlsli"
#define FOG_MAX max
#define FOG_CLAMP clamp
#define FOG_SQRT sqrt
#include "volumetric_phase.inc"

#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
cbuffer SceneFrameUniforms : register(b1) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
    uint4 lightGrid;
    uint4 lightExtent;
    float4 lightDepth;
    float4 lightViewDepth;
#define DUCT_CLUSTERED_LIGHTS
#define MEDIUM_F4 float4
#define MEDIUM_U4 uint4
#include "camera_medium_frame.inc"
#undef MEDIUM_F4
#undef MEDIUM_U4
};
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
cbuffer ShadowUniforms : register(b2) {
    float4x4 shadowMatrix[4];
    float4 splitDepth;
    float4 texelWorld;
    float4 depthRange;
    float4 viewForwardNear;
    float4 offsetsBlend;
    uint4 shadowFlags;
    float4 pcssParams;
};
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> csm0 : register(t3);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState csmSampler0 : register(s3);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> csm1 : register(t4);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState csmSampler1 : register(s4);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> csm2 : register(t5);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState csmSampler2 : register(s5);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> csm3 : register(t6);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState csmSampler3 : register(s6);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> shadowAtlas : register(t7);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
SamplerState shadowSampler : register(s7);
#ifdef __spirv__
[[vk::binding(8, 0)]]
#endif
StructuredBuffer<uint> shadowMetadata : register(t8);
#ifdef __spirv__
[[vk::binding(12, 0)]]
#endif
StructuredBuffer<uint> lightTable : register(t12);
#ifdef __spirv__
[[vk::binding(10, 0), vk::combinedImageSampler]]
#endif
TextureCube<float4> irradiance : register(t10);
#ifdef __spirv__
[[vk::binding(10, 0), vk::combinedImageSampler]]
#endif
SamplerState irradianceSampler : register(s10);
#ifdef __spirv__
[[vk::binding(11, 0), vk::image_format("rgba16f")]]
#endif
RWTexture3D<float4> currentSource : register(u11);

#define DUCT_SHADOW_FRAC frac
#define DUCT_LOCAL_FLAGS shadowFlags
#define DUCT_LOCAL_WORD(i) shadowMetadata[i]
#define DUCT_LOCAL_DEPTH(uv) shadowAtlas.SampleLevel(shadowSampler, uv, 0.0)
#define DUCT_LOCAL_POPCOUNT countbits
#define DUCT_LOCAL_UINT asuint
#define DUCT_LOCAL_FLOAT_BITS asuint
#include "../../common/local_shadows.inc"

float3 CascadeCoordinate(int cascade, float3 p) {
    float4 clip = mul(shadowMatrix[cascade], float4(p, 1));
    return float3(0.5 * clip.xy / clip.w + 0.5, clip.z / clip.w);
}

bool OutsideCascade(float3 uvz) {
    return any(uvz < 0.0) || any(uvz > 1.0);
}

float FroxelDirectionalVisibility(float3 p, float phase) {
    if (shadowFlags.x == 0u) return 1.0;
    float depth = dot(p - currentEyeNear.xyz, viewForwardNear.xyz);
    if (depth < viewForwardNear.w || depth > splitDepth.w) return 1.0;
    int primary = depth <= splitDepth.x ? 0 : depth <= splitDepth.y ? 1 :
                  depth <= splitDepth.z ? 2 : 3;
    int active = primary;
    if (primary < 3) {
        float first = primary == 0 ? viewForwardNear.w : splitDepth[primary - 1];
        float end = splitDepth[primary];
        float band = (end - first) * offsetsBlend.z;
        if (band > 0.0 && phase < saturate((depth - end + band) / band))
            ++active;
    }
    float3 uvz = CascadeCoordinate(active, p);
    if (OutsideCascade(uvz)) {
        int neighbor = active != primary ? primary : min(primary + 1, 3);
        uvz = CascadeCoordinate(neighbor, p);
        if (OutsideCascade(uvz) && primary > 0 && active == primary) {
            neighbor = primary - 1;
            uvz = CascadeCoordinate(neighbor, p);
        }
        if (OutsideCascade(uvz)) return 1.0;
        active = neighbor;
    }
    float bias = min(max(offsetsBlend.x, 0.0), 1.0) * texelWorld[active] / depthRange[active];
    float stored;
    if (active == 0) stored = csm0.SampleLevel(csmSampler0, uvz.xy, 0);
    else if (active == 1) stored = csm1.SampleLevel(csmSampler1, uvz.xy, 0);
    else if (active == 2) stored = csm2.SampleLevel(csmSampler2, uvz.xy, 0);
    else stored = csm3.SampleLevel(csmSampler3, uvz.xy, 0);
    float fadeWidth = offsetsBlend.w * splitDepth.w;
    float fade = fadeWidth > 0.0 ? saturate((depth - splitDepth.w + fadeWidth) / fadeWidth) : 0.0;
    return lerp(uvz.z - bias <= stored ? 1.0 : 0.0, 1.0, fade);
}

float FroxelLocalVisibility(uint light, float3 p, float3 origin) {
    if (shadowFlags.y == 0u) return 1.0;
    uint count = shadowMetadata[0];
    if (count == 0u) return 1.0;
    uint index = 0u;
    [unroll] for (uint step = 32u; step != 0u; step >>= 1u) {
        uint next = index + step;
        if (next < count && shadowMetadata[4u + 8u * next] <= light)
            index = next;
    }
    uint word = 4u + 8u * index;
    if (shadowMetadata[word] != light) return 1.0;
    uint first = shadowMetadata[word + 1u];
    uint mask = shadowMetadata[word + 2u];
    uint kind = shadowMetadata[word + 3u];
    uint basisIndex = kind == 2u ? 4u : 0u;
    LocalShadowFace basis = ReadLocalShadowFace(first + basisIndex);
    uint canonical = LocalShadowReceiverFace(kind, p, origin, basis);
    if ((mask & (1u << canonical)) == 0u) return 1.0;
    LocalShadowFace face = basis;
    if (canonical != basisIndex)
        face = ReadLocalShadowFace(LocalShadowSlot(canonical, first, mask));
    float4 clip = ProjectLocalShadow(face, p);
    if (clip.w <= face.projection.x) return 1.0;
    float3 uvz = clip.xyz / clip.w;
    uvz.xy = uvz.xy * 0.5 + 0.5;
    if (OutsideCascade(uvz)) return 1.0;
    float2 texel = min(floor(uvz.xy * face.tile.z), face.tile.zz - 1.0) + 0.5;
    float stored = DUCT_LOCAL_DEPTH((face.tile.xy + texel) / float(shadowMetadata[2u]));
    return uvz.z <= stored ? 1.0 : 0.0;
}

float3 LightVector(uint word) {
    return asfloat(uint3(lightTable[word], lightTable[word + 1u], lightTable[word + 2u]));
}

float3 RotateEmitter(float4 q, float3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

float3 FroxelLocalLight(float3 p, float3 ray, float2 q, float g) {
    if (lightGrid.z == 0u) return 0.0;
    float depth = dot(lightViewDepth, float4(p, 1));
    if (depth > lightDepth.y) return 0.0;
    uint z = uint(clamp(floor(24.0 * log(max(depth, lightDepth.x) / lightDepth.x) /
                              lightDepth.w), 0.0, 23.0));
    uint2 tile = min(uint2(q * float2(lightExtent.xy)) / 32u, lightGrid.xy - 1u);
    uint first = 16u * lightGrid.w + ((z * lightGrid.y + tile.y) * lightGrid.x + tile.x) * lightGrid.z;
    float3 sum = 0.0;
    for (uint word = 0; word < lightGrid.z; ++word) {
        uint bits = lightTable[first + word];
        while (bits != 0u) {
            uint index = word * 32u + uint(firstbitlow(bits));
            bits &= bits - 1u;
            uint light = index * 16u;
            uint packed = lightTable[light + 13u];
            uint kind = packed & 3u;
            float scattering = f16tof32(((packed >> 2u) & 0xffffu) ^ 0x3c00u);
            if (scattering == 0.0) continue;
            float3 origin = LightVector(light);
            float3 v = p - origin;
            float r2 = dot(v, v);
            if (r2 <= 0) continue;
            float3 direction = v * rsqrt(r2);
            float incident;
            float d2 = r2;
            float range = asfloat(lightTable[light + 3u]);
            if (kind == 2u) {
                float4 rotation = float4(LightVector(light + 4u), asfloat(lightTable[light + 7u]));
                float3 x = RotateEmitter(rotation, float3(1, 0, 0));
                float3 y = RotateEmitter(rotation, float3(0, 1, 0));
                float cosine = dot(cross(x, y), direction);
                if (cosine <= 0.0) continue;
                float2 size = asfloat(uint2(lightTable[light + 12u], lightTable[light + 14u]));
                float2 nearest = clamp(float2(dot(v, x), dot(v, y)), -0.5 * size, 0.5 * size);
                float3 delta = v - x * nearest.x - y * nearest.y;
                d2 = dot(delta, delta);
                range = asfloat(lightTable[light + 15u]);
                incident = min(6.28318530718, size.x * size.y * cosine / max(r2, 1e-4));
            } else {
                float angular = 1.0;
                if (kind == 1u) {
                    float outer = asfloat(lightTable[light + 7u]);
                    float inner = asfloat(lightTable[light + 12u]);
                    float c = dot(direction, LightVector(light + 4u));
                    angular = inner <= outer ? (c >= outer ? 1.0 : 0.0) :
                                               saturate((c - outer) / (inner - outer));
                }
                incident = angular * angular / max(r2, 1e-4);
            }
            float ratio = d2 / (range * range);
            float window = saturate(1.0 - ratio * ratio);
            if (window == 0.0 || incident == 0.0) continue;
            float amount = incident * window * window * scattering * asfloat(lightTable[light + 11u]);
            sum += LightVector(light + 8u) * amount * VolumetricPhase(g, dot(ray, -direction)) *
                   FroxelLocalVisibility(index, p, origin);
        }
    }
    return sum;
}

groupshared float3 ambient;

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex) {
    if (groupIndex == 0u) {
        ambient = 0.0;
        if (ambientScale.x > 0.0) {
            const float3 x = float3(1, 0, 0), y = float3(0, 1, 0), z = float3(0, 0, 1);
            ambient = (irradiance.SampleLevel(irradianceSampler, x, 0).rgb +
                       irradiance.SampleLevel(irradianceSampler, -x, 0).rgb +
                       irradiance.SampleLevel(irradianceSampler, y, 0).rgb +
                       irradiance.SampleLevel(irradianceSampler, -y, 0).rgb +
                       irradiance.SampleLevel(irradianceSampler, z, 0).rgb +
                       irradiance.SampleLevel(irradianceSampler, -z, 0).rgb) * ambientScale.x;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (any(id >= gridHistory.xyz)) return;
    float s = currentEyeNear.w, D = distanceAnisotropyExtinction.x;
    float begin = max(ambientScale.y, FroxelBoundary(id.z, s, D, ambientScale.z));
    float end = FroxelBoundary(id.z + 1u, s, D, ambientScale.z);
    float density = fogDensityHeightFalloffStart.x * distanceAnisotropyExtinction.w;
    if (end <= begin || density <= 0.0) {
        currentSource[id] = 0;
        return;
    }
    uint key = id.x * 1664525u ^ id.y * 22695477u ^ id.z * 747796405u;
    key = (key ^ (key >> 16u)) * 2246822519u;
    float3 phase = frac(jitterHistoryWeight.xyz +
                        float3(key & 1023u, (key >> 10u) & 1023u, (key >> 20u) & 1023u) / 1024.0);
    float2 q = (float2(id.xy) + phase.xy) / float2(gridHistory.xy);
    float3 ray = FroxelRay(q);
    float3 world = currentEyeNear.xyz + ray * lerp(begin, end, phase.z);
    float exponent = -fogDensityHeightFalloffStart.z *
                     (world.y - fogDensityHeightFalloffStart.y);
    float sigmaT = min(65000.0, density * exp(clamp(exponent, -80.0, 80.0)));
    float3 albedo = saturate(fogColorMaxOpacity.rgb);
    float c = dot(ray, sunDirectionScattering.xyz);
    float g = distanceAnisotropyExtinction.z;
    float3 ambientLight;
    bool hasProbes = FroxelProbeAmbient(world, ray, ambientLight);
    float sunVis = 1.0;
    if (shadowFlags.x != 0u &&
        (sunDirectionScattering.w > 0.0 || (!hasProbes && ambientScale.x > 0.0))) {
        float3 a = currentEyeNear.xyz + ray * lerp(begin, end, 0.5 * phase.z);
        float3 b = a + ray * (0.5 * (end - begin));
        sunVis = 0.5 * (FroxelDirectionalVisibility(a, phase.z) +
                        FroxelDirectionalVisibility(b, frac(phase.z + 0.5)));
    }
    if (!hasProbes)
        ambientLight = ambient * lerp(0.15, 1.0, sunVis);
    float3 sunlight = sunIrradianceInscattering.rgb * sunDirectionScattering.w *
                      VolumetricPhase(g, c) * sunVis;
    float3 source = sigmaT * albedo * (ambientLight + sunlight + FroxelLocalLight(world, ray, q, g));
    if (id.z >= 124u) {
        float3 farTint = albedo + sunIrradianceInscattering.rgb * sunIrradianceInscattering.w *
                                  pow(saturate(c), 8.0);
        source = lerp(source, sigmaT * farTint, smoothstep(123.0, 127.0, float(id.z)));
    }
    source = min(source, 65000.0);
    currentSource[id] = float4(all(isfinite(source)) ? source : 0.0, sigmaT);
}
