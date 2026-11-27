#include "../common/ray_bake_constants.inc"

static const float Pi = 3.141592653589793;
static const float Far = 3.402823466e38;
static const float Eps = 1.1920928955078125e-7;
float Luminance(float3 v) { return dot(v, float3(.2126, .7152, .0722)); }
struct Surface {
    float3 p, ng;
    uint primitive;
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
    uint reverseTwin;
#endif
};
// Scene positions, including lights and work items, are already relative to worldOrigin.
struct Ray {
    float3 p, d, shifted;
    uint primitive;
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
    uint reverseTwin;
#endif
    float bias;
};
Ray SpawnAtProbe(float3 position, float3 direction) {
    Ray r;
    r.p = r.shifted = position;
    r.d = direction;
    r.primitive = DUCT_RAY_BAKE_NO_AUX;
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
    r.reverseTwin = DUCT_RAY_BAKE_NO_AUX;
#endif
    r.bias = 0;
    return r;
}

Ray Spawn(Surface s, float3 d) {
    Ray r;
    r.p = s.p; r.d = d; r.primitive = s.primitive;
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
    r.reverseTwin = s.reverseTwin;
#endif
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
    float planeOffset; // Only computed for the probe placement queries.
};

// Neither placement query is a shadow ray. In particular, a counterface must cover
// the same ray under the ordinary closest-hit edge rule (and pass MASK coverage).
static const uint RayClosest = 0, RayShadow = 1, RayPlacement = 2, RayCounterface = 3;

float4 PlacementPlane(RayBakeHit hit) { return float4(hit.ng, hit.planeOffset); }

float PlacementPlaneOffset(float3 normal, float3 anchor) {
    precise float offset = dot(normal, anchor);
    return offset;
}

bool IsPlacementCounterface(RayBakeHit candidate, float4 opposite) {
    // Compare represented planes, not the rounded distances reported by traversal.
    // Distinct parallel layers do not become one sheet just because their t values are close.
    return all(PlacementPlane(candidate) == -opposite);
}

float PlacementCounterfaceLimit(Ray ray, RayBakeHit back) {
    const float3 magnitude = abs(ray.p) + abs(ray.d * back.t);
    // Pad only candidate enumeration for FP32 origin/plane arithmetic and native traversal.
    // The exact plane comparison, not this window, decides whether a hit is coincident.
    const float error = (64 * Eps) * (1 + dot(abs(back.ng), magnitude));
    const float incidence = abs(dot(back.ng, ray.d));
    return incidence == 0 ? Far : back.t + error / incidence;
}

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
