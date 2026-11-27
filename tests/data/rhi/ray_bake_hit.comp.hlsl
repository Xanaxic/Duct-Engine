#include "../../../shaders/src/common/ray_bake_constants.inc"
// One leaf has an original MASK triangle, its mirrored copy and a probe-only wall behind it.
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
static const uint One = 0x3f800000u;
static const uint4 Zeros = uint4(0, 0, 0, 0);
static const uint Cutoff = asuint(128.0 / 255.0);
static const uint4 sceneData[44] = {
    uint4(4, 1, 6, 3), uint4(18, 4, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 29),
    uint4(0, 0, asuint(-1.0), 0), uint4(asuint(4.0), asuint(3.0), 0, 0x80000003u),
    uint4(0, 0, 0, 3), uint4(One, 0, 0, 55),
    uint4(0, One, 0, DUCT_RAY_BAKE_LIGHTMAP | DUCT_RAY_BAKE_PROBE), uint4(0, 0, One, 9),
    uint4(asuint(4.0), 0, 0, 3), uint4(asuint(4.0), asuint(3.0), 0, 56),
    uint4(asuint(2.0), 0, 0, DUCT_RAY_BAKE_LIGHTMAP | DUCT_RAY_BAKE_PROBE), uint4(0, 0, One, 12),
    uint4(0, 0, asuint(-1.0), 1), uint4(One, 0, asuint(-1.0), 57),
    uint4(0, One, asuint(-1.0), DUCT_RAY_BAKE_PROBE), uint4(0, 0, One, 0xffffffffu),
    Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, uint4(0, 0, 0, 26),
    uint4(One, 0, 0, One), uint4(0, One, 0, Cutoff), uint4(0, 2, 2, 0),
    Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, Zeros, Zeros,
    uint4(0, 0, One, 0), uint4(One, 0, One, 0), uint4(0, One, One, 0),
    uint4(0, 0, One, 0), uint4(0, One, One, 0), uint4(One, 0, One, 0)
};
#include "../../../shaders/src/render_runtime/ray_bake_common.hlsli"
#include "../../../shaders/src/render_runtime/ray_bake_mask.hlsli"
#include "../../../shaders/src/render_runtime/ray_bake_trace_sw.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    Surface start;
    const bool edge = id.x == 1;
    start.p = edge ? float3(.25, .75, 1) : float3(.125, .5, 1);
    start.ng = float3(0, 0, 1);
    start.primitive = 0xffffffffu;
    if (id.x >= 4) {
        const float x = (id.x & 1u) == 0 ? .625 : .125;
        start.p.xy = id.x >= 6 && id.x < 8 ? float2(4 - 2 * x, .75) : float2(x, .25);
        const Ray sample = SpawnAtProbe(start.p, float3(0, 0, -1));
        const uint participation = id.x == 8 ? DUCT_RAY_BAKE_LIGHTMAP : DUCT_RAY_BAKE_PROBE;
        RayBakeHit visible;
        const bool closest = TraceClosest(
            sample, MakeRayBakePolicy(sample, 3.0, participation), visible);
        const bool shadow = TraceAnyHit(
            sample, MakeRayBakePolicy(sample, 1.5, participation));
        output[id.x] = float4(closest, shadow, visible.t, visible.materialId == 1);
        return;
    }
    const Ray ray = Spawn(start, float3(0, 0, -1));
    RayBakePolicy policy = MakeRayBakePolicy(ray, 2, DUCT_RAY_BAKE_LIGHTMAP);
    RayBakeHit hit;
    const bool found = TraceClosest(ray, policy, hit);
    if (!found) {
        output[id.x] = -1;
    } else if (id.x < 2) {
        output[id.x] = float4(hit.barycentrics, hit.t);
    } else if (id.x == 2) {
        output[id.x] = float4(hit.primitiveId, hit.materialId, hit.auxIndex, hit.frontFace);
    } else {
        const bool anyHit = TraceAnyHit(ray, policy);
        policy.participationMask = 4;
        const bool excluded = TraceAnyHit(ray, policy);
        policy.participationMask = DUCT_RAY_BAKE_LIGHTMAP;
        policy.tMin = 1.5;
        const bool tooNear = TraceAnyHit(ray, policy);
        start.p.z = 0;
        start.primitive = hit.primitiveId;
        const Ray self = Spawn(start, ray.d);
        const bool selfHit = TraceAnyHit(self, MakeRayBakePolicy(self, .5, DUCT_RAY_BAKE_LIGHTMAP));
        output[id.x] = float4(excluded, tooNear, selfHit, anyHit);
    }
}
