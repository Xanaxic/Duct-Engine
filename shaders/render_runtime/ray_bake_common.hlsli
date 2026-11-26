#include "../common/ray_bake_constants.inc"

static const float Pi = 3.141592653589793;
static const float Far = 3.402823466e38;
static const float Eps = 1.1920928955078125e-7;
float Luminance(float3 v) { return dot(v, float3(.2126, .7152, .0722)); }
struct Surface {
    float3 p, ng;
    uint primitive;
};
// Scene positions, including lights and work items, are already relative to worldOrigin.
struct Ray {
    float3 p, d, shifted;
    uint primitive;
    float bias;
};
Ray Spawn(Surface s, float3 d) {
    Ray r;
    r.p = s.p; r.d = d; r.primitive = s.primitive;
    float error = 8*Eps * dot(abs(s.ng), abs(s.p) + 1.0);
    r.bias = min(.000125, error / max(abs(dot(s.ng,d)), .0625));
    r.shifted = s.p + r.bias*d;
    return r;
}

struct RayBakeHit {
    float t;
    uint primitiveId, materialId;
    float3 ng;
    float3 barycentrics; // weights for p0, p1, p2 in the packed winding
    bool frontFace;
    uint auxIndex;
};

struct RayBakePolicy {
    float tMin, tMax;
    uint participationMask, selfPrimitive;
};

RayBakePolicy MakeRayBakePolicy(Ray ray, float tMax, uint participationMask) {
    RayBakePolicy policy;
    policy.tMin = 0;
    policy.tMax = tMax;
    policy.participationMask = participationMask;
    policy.selfPrimitive = ray.primitive;
    return policy;
}
