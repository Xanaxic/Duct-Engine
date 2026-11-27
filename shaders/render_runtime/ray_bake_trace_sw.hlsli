bool IntersectBox(Ray r, float3 lo, float3 hi, float tMin, float limit, out float nearT) {
    float farT = limit;
    nearT = tMin;
    [unroll] for (uint j = 0; j < 3; ++j) {
        if (r.d[j] == 0) {
            if (r.p[j] < lo[j] || r.p[j] > hi[j]) return false;
        } else {
            float a = (lo[j]-r.p[j])/r.d[j], b = (hi[j]-r.p[j])/r.d[j];
            float entry = min(a,b), leave = max(a,b);
            nearT = max(nearT, entry - abs(entry)*(4*Eps));
            farT = min(farT, leave + abs(leave)*(4*Eps));
        }
    }
    return nearT <= farT;
}

// Common dominant-axis projection. Adjacent triangles use the same operations on
// their shared endpoints (precise prevents contraction of one edge product).
bool ShearedHit(float3 a, float3 b, float3 c, float3 d, bool shadow, out float t,
                out float3 barycentrics) {
    t = 0;
    barycentrics = 0;
    float3 ad = abs(d);
    uint z = ad.x > ad.y ? 0 : 1;
    if (ad.z > ad[z]) z = 2;
    uint x = (z+1)%3, y = (x+1)%3;
    if (d[z] < 0) { uint swapAxis = x; x = y; y = swapAxis; }
    float2 shear = float2(d[x],d[y])/d[z];
    precise float2 A = float2(a[x],a[y])-shear*a[z];
    precise float2 B = float2(b[x],b[y])-shear*b[z];
    precise float2 C = float2(c[x],c[y])-shear*c[z];
    precise float3 l = float3(B.x*C.y,C.x*A.y,A.x*B.y);
    precise float3 h = float3(B.y*C.x,C.y*A.x,A.y*B.x);
    precise float3 e = l-h;
    float3 band = shadow ? (abs(l)+abs(h))*(8*Eps) : 0;
    if (any(e < -band) && any(e > band)) return false;
    precise float det = (e.x+e.y)+e.z;
    if (det == 0) return false; // parallel ray or zero projected area
    precise float depth = dot(e, float3(a[z],b[z],c[z])/d[z]);
    t = depth/det;
    barycentrics = e/det;
    return true;
}

// The emitting triangle and its certified reversed copy start at o'. For every
// other primitive, P covers [P,o'] and the rest without a second tree walk.
bool IntersectTriangle(uint tri, Ray r, RayBakePolicy policy, uint operation,
                       out RayBakeHit hit) {
    hit = (RayBakeHit)0;
    uint base = sceneData[0].z + tri*DUCT_RAY_BAKE_TRIANGLE_WORDS;
    uint4 first = sceneData[base], second = sceneData[base+1], last = sceneData[base+2];
    if ((last.w & policy.participationMask) == 0) return false;
    float3 p0 = asfloat(first.xyz), p1 = asfloat(second.xyz), p2 = asfloat(last.xyz);
    bool self = second.w == policy.selfPrimitive
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
                || second.w == r.reverseTwin
#endif
                ;
    float3 origin = self ? r.shifted : r.p;
    float3 e1 = p1-p0, e2 = p2-p0, s = origin-p0;
    float3 h = cross(r.d,e2), k = cross(s,e1);
    float det = dot(e1,h), u = dot(s,h), v = dot(r.d,k);
    float w = det-u-v, depth = dot(e2,k);
    // Bound cancellation by the absolute scalar triple-product terms, not |det|.
    float3 crossBound = abs(r.d.yzx*e2.zxy) + abs(r.d.zxy*e2.yzx);
    float permanent = dot(abs(e1)+abs(s),crossBound) +
        dot(abs(r.d),abs(s.yzx*e1.zxy)+abs(s.zxy*e1.yzx));
    float edgeBand = (24*Eps)*permanent;
    float t;
    float3 barycentrics;
    if (abs(det) > edgeBand && min(abs(u),min(abs(v),abs(w))) > edgeBand) {
        if (det > 0 ? min(u,min(v,w)) < 0 : max(u,max(v,w)) > 0) return false;
        t = depth/det;
        barycentrics = float3(w,u,v)/det;
    } else if (!ShearedHit(p0-origin,p1-origin,p2-origin,r.d,operation == RayShadow,t,barycentrics)) {
        return false;
    }
    // The near interval is closed for all other geometry, including exact corner contact.
    if (t < 0 || (self && t == 0)) return false;
    if (self) t += r.bias;
    if (!(t >= policy.tMin && t < policy.tMax)) return false;
    uint4 geometric = sceneData[base+3];
    if (geometric.w != DUCT_RAY_BAKE_NO_AUX &&
        !EvaluateMaskCoverage(first.w, geometric.w, barycentrics)) return false;
    hit.t = t;
    hit.primitiveId = second.w;
    hit.materialId = first.w;
    hit.ng = asfloat(geometric.xyz);
    hit.barycentrics = barycentrics;
    hit.frontFace = dot(hit.ng,r.d) < 0;
    hit.auxIndex = geometric.w;
    if (operation == RayPlacement || operation == RayCounterface)
        hit.planeOffset = PlacementPlaneOffset(hit.ng, p0);
    return true;
}

bool TraceRay(Ray r, RayBakePolicy policy, uint operation, float4 opposite, out RayBakeHit hit) {
    uint4 geometry = sceneData[0];
    hit = (RayBakeHit)0;
    bool found = false;
    if (geometry.y == 0) return false;
    uint stack[64], top = 0, node = 0;
    [loop] for (;;) {
        uint a = geometry.x + 2*node;
        uint4 lo = sceneData[a], hi = sceneData[a+1];
        if ((hi.w & 0x80000000u) != 0) {
            uint count = hi.w & 0x7fffffffu;
            for (uint i = 0; i < count; ++i) {
                RayBakeHit candidate;
                if (IntersectTriangle(lo.w+i,r,policy,operation,candidate)) {
                    if (operation == RayCounterface && !IsPlacementCounterface(candidate, opposite))
                        continue;
                    hit = candidate;
                    if (operation == RayShadow || operation == RayCounterface) return true;
                    policy.tMax = candidate.t;
                    found = true;
                }
            }
        } else {
            uint l = geometry.x + 2*lo.w, h = geometry.x + 2*hi.w;
            float tl, tr;
            bool left = IntersectBox(r,asfloat(sceneData[l].xyz),asfloat(sceneData[l+1].xyz),policy.tMin,policy.tMax,tl);
            bool right = IntersectBox(r,asfloat(sceneData[h].xyz),asfloat(sceneData[h+1].xyz),policy.tMin,policy.tMax,tr);
            if (left && right) {
                stack[top++] = tl <= tr ? hi.w : lo.w;
                node = tl <= tr ? lo.w : hi.w;
                continue;
            }
            if (left || right) { node = left ? lo.w : hi.w; continue; }
        }
        if (!top) break;
        node = stack[--top];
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
