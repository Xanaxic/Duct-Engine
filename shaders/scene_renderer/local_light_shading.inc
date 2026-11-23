float3 ReadLightVector(uint word) {
    return float3(asfloat(lightTable[word]), asfloat(lightTable[word + 1u]),
                  asfloat(lightTable[word + 2u]));
}

#ifdef DUCT_FRAME
#if defined(float3)
#define DUCT_RECT_GLSL
#endif
#endif
#include "rect_light.inc"

float3 SumLocalLights(float2 pixel, float3 worldPosition, float3 normal,
#ifdef DUCT_CSM
                      float3 geometricNormal,
#endif
                      float3 viewDir,
                      float nDotV, float3 albedo, float3 f0, float metallic, float roughness,
                      bool hasBakedSurface) {
    const uint4 grid = DUCT_FRAME(lightGrid);
    const uint4 extent = DUCT_FRAME(lightExtent);
    const float4 clipDepth = DUCT_FRAME(lightDepth);
    const float depth = dot(DUCT_FRAME(lightViewDepth), float4(worldPosition, 1.0));
    const float slice = clipDepth.z != 0.0
        ? log(max(depth, clipDepth.x) / clipDepth.x) / clipDepth.w
        : (depth - clipDepth.x) / (clipDepth.y - clipDepth.x);
    const uint z = uint(clamp(floor(24.0 * slice), 0.0, 23.0));
    const uint2 tile = min(uint2(max(pixel - float2(extent.zw), float2(0.0, 0.0))) / 32u,
                           grid.xy - 1u);
    const uint cluster = (z * grid.y + tile.y) * grid.x + tile.x;
    const uint firstWord = 16u * grid.w + cluster * grid.z;
    float3 sum = float3(0.0, 0.0, 0.0);
    for (uint word = 0u; word < grid.z; ++word) {
        uint bits = lightTable[firstWord + word];
        while (bits != 0u) {
#ifdef DUCT_CSM
            const uint lightIndex = word * 32u + uint(firstbitlow(bits));
            const uint light = lightIndex * 16u;
#else
            const uint light = (word * 32u + uint(firstbitlow(bits))) * 16u;
#endif
            bits &= bits - 1u;
            const uint word13 = lightTable[light + 13u];
            if (hasBakedSurface && (word13 & 0x80000000u) != 0u)
                continue;
            const uint kind = word13 & 0x7fffffffu;
            if (kind == 2u) {
#ifdef DUCT_CSM
                float3 area =
#else
                sum +=
#endif
                    RectLighting(light, worldPosition, normal, viewDir, nDotV, albedo, f0,
                                 metallic, roughness);
#ifdef DUCT_CSM
                if (DUCT_LOCAL_FLAGS.y != 0u && dot(area, area) > 0.0) {
                    float3 origin = ReadLightVector(light);
                    float4 q = float4(ReadLightVector(light + 4u), asfloat(lightTable[light + 7u]));
                    float3 x = RectRotate(q, float3(1, 0, 0));
                    float3 y = RectRotate(q, float3(0, 1, 0));
                    float2 halfSize = 0.5 * float2(asfloat(lightTable[light + 12u]),
                                                   asfloat(lightTable[light + 14u]));
                    float3 r = worldPosition - origin;
                    float2 nearest = clamp(float2(dot(r, x), dot(r, y)), -halfSize, halfSize);
                    float3 toward = x * nearest.x + y * nearest.y - r;
                    float3 direction = dot(toward, toward) > 0.0 ? normalize(toward) : -cross(x, y);
                    area *= SampleLocalShadow(lightIndex, worldPosition, geometricNormal, origin,
                                              direction, pixel - float2(extent.zw), x, y);
                }
                sum += area;
#endif
                continue;
            }
            const float3 v = worldPosition - ReadLightVector(light);
            const float distanceSq = dot(v, v);
            const float range = asfloat(lightTable[light + 3u]);
            if (distanceSq <= 0.0 || distanceSq >= range * range) {
                continue;
            }
            const float3 direction = v * rsqrt(distanceSq);
            float angular = 1.0;
            if (kind == 1u) {
                const float cosOuter = asfloat(lightTable[light + 7u]);
                const float cosInner = asfloat(lightTable[light + 12u]);
                const float c = dot(direction, ReadLightVector(light + 4u));
                angular = cosInner <= cosOuter ? (c >= cosOuter ? 1.0 : 0.0)
                                               : clamp((c - cosOuter) / (cosInner - cosOuter),
                                                       0.0, 1.0);
                angular *= angular;
            }
            const float normalizedSq = distanceSq / (range * range);
            const float window = max(1.0 - normalizedSq * normalizedSq, 0.0);
            const float irradiance = asfloat(lightTable[light + 11u]) * window * window * angular
                                    / max(distanceSq, 0.0001);
#ifdef DUCT_CSM
            float3 contribution =
#else
            sum +=
#endif
                EvaluateDirectLight(normal, viewDir, -direction, nDotV, albedo, f0, metallic,
                                    roughness, ReadLightVector(light + 8u), irradiance);
#ifdef DUCT_CSM
            if (DUCT_LOCAL_FLAGS.y != 0u && dot(contribution, contribution) > 0.0) {
                const float3 zero = float3(0.0, 0.0, 0.0);
                contribution *= SampleLocalShadow(
                    lightIndex, worldPosition, geometricNormal, ReadLightVector(light),
                    -direction, pixel - float2(extent.zw), zero, zero);
            }
            sum += contribution;
#endif
        }
    }
    return sum;
}
