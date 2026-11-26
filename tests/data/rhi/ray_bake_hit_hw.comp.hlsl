#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
RaytracingAccelerationStructure bakeTlas : register(t2, space0);

static const uint One = 0x3f800000u;
static const uint4 sceneData[14] = {
    uint4(4, 2, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 0),
    uint4(One, 0, 0, 7), uint4(0, One, 0, 10), uint4(0, 0, One, 0),
    uint4(0xbf000000u, 0, 0, 50), uint4(0, 0x3eaaaaabu, 0, 11), uint4(0, 0, One, 1),
    uint4(12, 1, 3, 0), uint4(12, 1, 6, 0), uint4(0, 0, One, 0), uint4(0, 0, 0, 0)
};
#include "../../../shaders/render_runtime/ray_bake_common.hlsli"
#include "../../../shaders/render_runtime/ray_bake_trace_hw.hlsli"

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
        start.p.z = -1;
    if (id.x == 4)
        start.p.z = 1e-7;
    if (id.x == 5 || id.x == 6)
        start.p.z = 0;
    const Ray ray = Spawn(start, float3(0, 0, back ? 1 : -1));
    const RayBakePolicy policy = MakeRayBakePolicy(ray, id.x == 7 ? 1 : 2,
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
