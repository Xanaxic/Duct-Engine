#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"
#define DUCT_SHADOW_FRAC frac
#include "../../common/shadow_rotation.inc"

struct ContactParameters {
    float4 projectionXY; // diagonal and logical NDC offset
    float4 inverseXY;    // inverse projection diagonal and offset for homogeneous x/y
    float4 inverseDepth; // inverse projection z and w, each scale and offset
    float4 lightLength;   // view-space direction, maximum ray length in metres
    float4 clipRange;     // near plane, fade distance, perspective flag
    uint4 extentPhase;    // width, height, per-output TAA phase, has temporal AO
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<ContactParameters> parameters;
#else
ConstantBuffer<ContactParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState depthSampler : register(s0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState normalSampler : register(s1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> temporalAo : register(t2);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState aoSampler : register(s2);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> visibility : register(u3);

float2 UnprojectDepth(float depth) {
    return depth * parameters.inverseDepth.xz + parameters.inverseDepth.yw;
}

float2 UnprojectXY(float2 pixelCenter, float2 invExtent, float invW) {
    return ((2.0 * pixelCenter * invExtent - 1.0) * parameters.inverseXY.xy +
            parameters.inverseXY.zw) * invW;
}

float2 ProjectToPixel(float3 p, float2 extent, bool perspective) {
    float w = perspective ? -p.z : 1.0;
    return ((p.xy / w) * parameters.projectionXY.xy + parameters.projectionXY.zw + 1.0) *
           (0.5 * extent);
}

float EdgeDistance(float2 pixel, float2 extent) {
    float2 edge = min(pixel, extent - pixel);
    return min(edge.x, edge.y);
}

float ContactVisibility(uint2 id) {
    float3 n;
    if (!DecodeSceneViewNormal(sceneViewNormal.Load(int3(id, 0)), n))
        return 1.0;

    const float2 extent = float2(parameters.extentPhase.xy);
    const float2 invExtent = rcp(extent);
    const bool perspective = parameters.clipRange.z != 0.0;
    const float2 pixel = float2(id) + 0.5;
    const float depth = sceneDepth.Load(int3(id, 0));
    const float2 zw = UnprojectDepth(depth);
    const float invW = rcp(zw.y);
    const float z = -zw.x * invW;
    const float fadeDepth = parameters.clipRange.y;
    if (z <= 0.0 || z >= fadeDepth)
        return 1.0;

    const float3 p = float3(UnprojectXY(pixel, invExtent, invW), -z);
    const float3 l = parameters.lightLength.xyz;
    const float nDotL = dot(n, l);
    const float nDotV = abs(dot(n, perspective ? normalize(-p) : float3(0.0, 0.0, 1.0)));
    if (nDotL <= 0.02 || nDotV <= 0.03)
        return 1.0;

    const float2 pixelScale = abs(2.0 * invExtent / parameters.projectionXY.xy);
    const float pixelMeters = max(pixelScale.x, pixelScale.y) * (perspective ? z : 1.0);
    const float lengthMeters = parameters.lightLength.w;
    const float bias = min(0.15 * lengthMeters, clamp(0.5 * pixelMeters, 0.001, 0.02));
    const float3 origin = p + bias * n;
    const float nearTravel = -origin.z - parameters.clipRange.x;
    if (nearTravel < 0.0)
        return 1.0;
    const float rayLength = l.z > 0.0 ? min(lengthMeters, nearTravel / l.z) : lengthMeters;
    const float rayPixels = length(ProjectToPixel(origin + rayLength * l, extent, perspective) -
                                   ProjectToPixel(origin, extent, perspective));
    if (rayPixels < 1.0)
        return 1.0;

    const float xi = ViewportShadowRotation(pixel, parameters.extentPhase.z) / 6.28318530718;
    const float stepLength = rayLength / 8.0;
    const float epsilon = clamp(0.25 * pixelMeters, 0.0005, 0.005);
    const float thickness = max(2.0 * epsilon,
                                min(0.05, 0.006 + 0.5 * pixelMeters + abs(l.z) * stepLength));
    float hit = 0.0;
    [loop] for (uint i = 0u; i < 8u; ++i) {
        const float3 q = origin + ((float(i) + 0.25 + 0.5 * xi) * stepLength) * l;
        const float2 target = ProjectToPixel(q, extent, perspective);
        if (any(target < 0.0) || any(target >= extent))
            break;
        const uint2 sampleId = uint2(target);
        if (all(sampleId == id))
            continue;
        const float sampleDepth = sceneDepth.Load(int3(sampleId, 0));
        if (sampleDepth >= 1.0)
            continue;

        const float2 bZw = UnprojectDepth(sampleDepth);
        const float bInvW = rcp(bZw.y);
        const float blockerZ = -bZw.x * bInvW;
        const float delta = -q.z - blockerZ;
        if (delta > epsilon && delta < thickness) {
            const float3 blocker =
                float3(UnprojectXY(float2(sampleId) + 0.5, invExtent, bInvW), -blockerZ);
            if (dot(blocker - p, n) <= epsilon)
                continue;
            const float strength = smoothstep(epsilon, 2.0 * epsilon, delta) *
                                   (1.0 - smoothstep(0.7 * thickness, thickness, delta)) *
                                   smoothstep(0.0, 12.0, EdgeDistance(target, extent));
            hit = max(hit, strength);
            if (hit >= 1.0)
                break;
        }
    }
    return 1.0 - hit * smoothstep(0.02, 0.15, nDotL) * smoothstep(0.03, 0.15, nDotV) *
           smoothstep(1.0, 3.0, rayPixels) * smoothstep(0.0, 12.0, EdgeDistance(pixel, extent)) *
           (1.0 - smoothstep(0.65 * fadeDepth, fadeDepth, z));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.extentPhase.xy))
        return;
    const float ao = parameters.extentPhase.w != 0u ? temporalAo.Load(int3(id.xy, 0)) : 1.0;
    visibility[id.xy] = float4(ao, ContactVisibility(id.xy), 0.0, 1.0);
}
