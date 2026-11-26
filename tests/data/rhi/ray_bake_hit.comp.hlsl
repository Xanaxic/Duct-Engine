// Packed scene with one leaf and a CCW unit triangle. All traversal and hit math is production.
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
static const uint One = 0x3f800000u;
static const uint4 sceneData[10] = {
    uint4(4, 1, 6, 1), uint4(0, 0, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 0),
    uint4(0, 0, 0, 0), uint4(One, One, 0, 0x80000001u),
    uint4(0, 0, 0, 3), uint4(One, 0, 0, 55), uint4(0, One, 0, 1), uint4(0, 0, One, 9)
};
#include "../../../shaders/render_runtime/ray_bake_common.hlsli"
#include "../../../shaders/render_runtime/ray_bake_trace_sw.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    Surface start;
    const bool edge = id.x == 1;
    start.p = edge ? float3(.25, .75, 1) : float3(.125, .5, 1);
    start.ng = float3(0, 0, 1);
    start.primitive = 0xffffffffu;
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
        policy.participationMask = 2;
        const bool excluded = TraceAnyHit(ray, policy);
        policy.participationMask = DUCT_RAY_BAKE_LIGHTMAP;
        policy.tMin = 1.5;
        const bool tooNear = TraceAnyHit(ray, policy);
        start.p.z = 0;
        start.primitive = hit.primitiveId;
        const Ray self = Spawn(start, ray.d);
        const bool selfHit = TraceAnyHit(self, MakeRayBakePolicy(self, 2, DUCT_RAY_BAKE_LIGHTMAP));
        output[id.x] = float4(excluded, tooNear, selfHit, anyHit);
    }
}
