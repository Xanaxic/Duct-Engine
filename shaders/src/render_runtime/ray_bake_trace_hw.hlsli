// Header word 0 points to the instance table. Each instance has three inverse-transpose
// rows with base primitive, geometry table address, and mirrored flag in their .w lanes.
// Each geometry record carries the face table address, source ordinal and material ID.
// The face table is shared by mesh artifact: each face stores an object-space normal and anchor.
bool TraceRay(Ray ray, RayBakePolicy policy, uint operation, float4 opposite, out RayBakeHit hit) {
    hit = (RayBakeHit)0;
    const uint mask = policy.participationMask & (DUCT_RAY_BAKE_LIGHTMAP | DUCT_RAY_BAKE_PROBE);
    if (mask == 0 || sceneData[0].y == 0)
        return false;

    const float magnitude = max(abs(ray.p.x), max(abs(ray.p.y), abs(ray.p.z)));
    const float backBias = max(ray.bias, (32 * Eps) * max(1.0, magnitude));
    RayDesc desc;
    desc.Origin = ray.p - backBias * ray.d;
    desc.Direction = ray.d;
    desc.TMin = 0;
    desc.TMax = policy.tMax + backBias;
    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(bakeTlas, RAY_FLAG_FORCE_NON_OPAQUE, mask, desc);

    bool found = false;
    float bound = policy.tMax;
    [loop] while (query.Proceed()) {
        if (query.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE)
            continue;

        const uint inst = sceneData[0].x + 3 * query.CandidateInstanceID();
        const uint4 nx = sceneData[inst], ny = sceneData[inst + 1], nz = sceneData[inst + 2];
        const uint4 geometry = sceneData[ny.w + query.CandidateGeometryIndex()];
        const uint index = query.CandidatePrimitiveIndex();
        const uint id = nx.w + geometry.y + index;
        const uint face = geometry.x + 2 * index;
        const float3 normal = asfloat(sceneData[face].xyz);
        const float3 anchor = asfloat(sceneData[face + 1].xyz);

        // Native t is measured from the backed-up origin. Re-evaluate the candidate plane
        // from the original origin for the closed near edge and open far edge.
        const float3x4 bakeToObject = query.CandidateWorldToObject3x4();
        const float3 d = mul((float3x3)bakeToObject, ray.d);
        const bool self = id == policy.selfPrimitive
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
                          || id == ray.reverseTwin
#endif
                          ;
        const float3 p = mul(bakeToObject, float4(self ? ray.shifted : ray.p, 1));
        const float divisor = dot(normal, d);
        const float tLocal = dot(normal, anchor - p) / divisor;
        if (divisor == 0 || (self ? !(tLocal > 0) : !(tLocal >= 0)))
            continue;
        const float t = tLocal + (self ? ray.bias : 0);
        if (!(t >= policy.tMin && t < bound))
            continue;

        const float2 uv = query.CandidateTriangleBarycentrics();
        const uint aux = geometry.w == DUCT_RAY_BAKE_NO_AUX
                             ? DUCT_RAY_BAKE_NO_AUX
                             : geometry.w + DUCT_RAY_MASK_CORNER_WORDS * index;
        if (aux != DUCT_RAY_BAKE_NO_AUX &&
            !EvaluateMaskCoverage(geometry.z, aux, float3(1 - uv.x - uv.y, uv)))
            continue;
        const float3 ng = normalize(mul(float3x3(asfloat(nx.xyz), asfloat(ny.xyz), asfloat(nz.xyz)),
                                       normal));
        const bool front = dot(ng, ray.d) < 0;
        float planeOffset = 0;
        if (operation == RayPlacement || operation == RayCounterface) {
            if (operation == RayCounterface && !all(ng == -opposite.xyz))
                continue;
            const float3 bakeAnchor = mul(query.CandidateObjectToWorld3x4(), float4(anchor, 1));
            planeOffset = PlacementPlaneOffset(ng, bakeAnchor);
            if (operation == RayCounterface && planeOffset != -opposite.w)
                continue;
        }
        hit.t = t;
        hit.primitiveId = id;
        hit.materialId = geometry.z;
        hit.ng = ng;
        hit.barycentrics = float3(1 - uv.x - uv.y, nz.w != 0 ? uv.yx : uv);
        hit.frontFace = front;
        hit.auxIndex = aux;
        hit.planeOffset = planeOffset;
        found = true;
        bound = t;
        query.CommitNonOpaqueTriangleHit();
        if (operation == RayShadow || operation == RayCounterface) {
            query.Abort();
            break;
        }
    }
    return found;
}

bool TraceClosest(Ray ray, RayBakePolicy policy, out RayBakeHit hit) {
    return TraceRay(ray, policy, RayClosest, 0, hit);
}

bool TraceAnyHit(Ray ray, RayBakePolicy policy) {
    RayBakeHit ignored;
    return TraceRay(ray, policy, RayShadow, 0, ignored);
}
