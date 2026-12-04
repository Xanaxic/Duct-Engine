#include "ocean_contact.hlsli"
// Seeds are linear texel indices per cross-section channel; -1 marks no solid yet.
static const float kNoSeed = -1.0;
// Beyond the 63-texel jump reach a field reports open water this far away, in metres.
static const float kUnreached = 64.0;

#ifdef DUCT_CONTACT_SEED
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sections : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sectionsSampler : register(s0, space0);
#else
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> seedIn : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState seedInSampler : register(s0, space0);
#endif

#ifdef DUCT_CONTACT_DISTANCE
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2DArray<float4> contactDistance : register(u2, space0);
#else
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> seedOut : register(u2, space0);
#endif

#ifndef DUCT_CONTACT_SEED
float2 SeedTexel(float seed) {
    const float row = floor(seed / float(kContactSide));
    return float2(seed - row * float(kContactSide), row);
}
#endif

#ifdef DUCT_CONTACT_SEED
void ContactSeedMain(uint3 id) {
    // Both levels' cross-sections share one attachment, side by side.
    const float4 winding = sections.Load(int3(id.x + id.z * kContactSide, id.y, 0));
    const float index = float(id.x + id.y * kContactSide);
    seedOut[id] = select(winding > 0.5, index, kNoSeed);
}
#elif defined(DUCT_CONTACT_DISTANCE)
void ContactDistanceMain(uint3 id) {
    const float4 seed = seedIn.Load(int4(id, 0));
    const float texel = kFoamLengths[ContactCascade(id.z)] / float(kContactSide);
    float4 distance;
    [unroll] for (uint i = 0; i < 4; ++i) {
        // Texel centres stand half a texel from the boundary on either side.
        const float centres = length(float2(id.xy) - SeedTexel(seed[i]));
        distance[i] = seed[i] < 0.0 ? kUnreached
                    : centres == 0.0 ? -0.5 * texel
                                     : (centres - 0.5) * texel;
    }
    contactDistance[id] = distance;
}
#else
struct ContactJump {
    uint step;
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<ContactJump> jump : register(b0, space1);

void ContactJumpMain(uint3 id) {
    float4 seed = kNoSeed;
    float4 nearest = 1e20;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 p = int2(id.xy) + int2(x, y) * int(jump.step);
            if (any(p < 0) || any(p >= int(kContactSide)))
                continue;
            const float4 candidate = seedIn.Load(int4(p, id.z, 0));
            [unroll] for (uint i = 0; i < 4; ++i) {
                const float2 delta = float2(id.xy) - SeedTexel(candidate[i]);
                const float d = dot(delta, delta);
                if (candidate[i] >= 0.0 && d < nearest[i]) {
                    nearest[i] = d;
                    seed[i] = candidate[i];
                }
            }
        }
    }
    seedOut[id] = seed;
}
#endif

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
#ifdef DUCT_CONTACT_SEED
    ContactSeedMain(id);
#elif defined(DUCT_CONTACT_DISTANCE)
    ContactDistanceMain(id);
#else
    ContactJumpMain(id);
#endif
}
