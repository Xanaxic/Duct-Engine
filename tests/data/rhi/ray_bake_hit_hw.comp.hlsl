#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
RaytracingAccelerationStructure bakeTlas : register(t2, space0);

static const uint One = 0x3f800000u;
static const uint4 Zeros = uint4(0, 0, 0, 0);
static const uint Cutoff = asuint(128.0 / 255.0);
static const uint4 sceneData[40] = {
    uint4(4, 3, 0, 0), uint4(18, 7, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 37),
    uint4(One, 0, 0, 7), uint4(0, One, 0, 13), uint4(0, 0, One, 0),
    uint4(0xbf000000u, 0, 0, 50), uint4(0, 0x3eaaaaabu, 0, 14), uint4(0, 0, One, 1),
    uint4(One, 0, 0, 100), uint4(0, One, 0, 15), uint4(0, 0, One, 0),
    uint4(16, 1, 3, 0), uint4(16, 1, 6, 0), uint4(16, 1, 1, 0xffffffffu),
    uint4(0, 0, One, 0), uint4(0, 0, 0, 0),
    Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, uint4(0, 0, 0, 32),
    Zeros, Zeros, Zeros, Zeros, Zeros, uint4(0, 0, 0, 32),
    uint4(One, 0, 0, One), uint4(0, One, 0, Cutoff), uint4(0, 2, 2, 0),
    Zeros, Zeros, uint4(0, 0, One, 0), uint4(One, 0, One, 0), uint4(0, One, One, 0)
};
#include "../../../shaders/src/render_runtime/ray_bake_common.hlsli"
#include "../../../shaders/src/render_runtime/ray_bake_mask.hlsli"
#include "../../../shaders/src/render_runtime/ray_bake_trace_hw.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const bool mirror = id.x == 2;
    const bool back = id.x == 3;
    Surface start;
    start.p = mirror ? float3(3.75, 1.5, 1) : float3(.125, .5, 1);
    start.ng = float3(0, 0, 1);
    start.primitive = id.x == 6 ? 8u : 0xffffffffu;
    if (id.x == 1)
        start.p.xy = float2(.25, .75);
    if (back)
        start.p.z = -.5;
    if (id.x == 4)
        start.p.z = 1e-7;
    if (id.x == 5 || id.x == 6)
        start.p.z = 0;
    if (id.x >= 9) {
        const bool hole = (id.x & 1u) != 0;
        const float x = hole ? .625 : .125;
        start.p.xy = id.x >= 11 && id.x < 13 ? float2(4 - 2 * x, .75) : float2(x, .25);
        const Ray sample = SpawnAtProbe(start.p, float3(0, 0, -1));
        const uint participation = id.x == 13 ? DUCT_RAY_BAKE_LIGHTMAP : DUCT_RAY_BAKE_PROBE;
        RayBakeHit visible;
        const bool closest = TraceClosest(
            sample, MakeRayBakePolicy(sample, 3.0, participation), visible);
        const bool shadow = TraceAnyHit(
            sample, MakeRayBakePolicy(sample, 1.5, participation));
        output[id.x] = float4(closest, shadow, visible.t, visible.materialId == 1);
        return;
    }
    const Ray ray = Spawn(start, float3(0, 0, back ? 1 : -1));
    const RayBakePolicy policy = MakeRayBakePolicy(ray, id.x == 6 ? .5 : (id.x == 7 ? 1 : 2),
                                                   DUCT_RAY_BAKE_LIGHTMAP);
    RayBakeHit hit;
    const bool closest = TraceClosest(ray, policy, hit);
    const bool anyHit = TraceAnyHit(ray, policy);
    if (id.x <= 2)
        output[id.x] = float4(hit.barycentrics, closest ? hit.primitiveId : -1);
    else if (id.x == 3)
        output[id.x] = float4(hit.materialId, hit.frontFace, hit.ng.z, closest);
    else if (id.x == 8)
        output[id.x] = float4(hit.primitiveId, hit.materialId, hit.frontFace, closest);
    else
        output[id.x] = float4(closest, anyHit, hit.t, ray.bias);
}
