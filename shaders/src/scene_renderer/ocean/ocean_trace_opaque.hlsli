float4 TraceAboveWaterOpaque(float3 P,float3 R,float3 start,float footprint,float facing) {
    float2 size=ocean.ssrExtent.xy;
    float4 a = mul(ocean.vp, float4(start, 1)), b = mul(ocean.vp, float4(start + R * ocean.ssr.w, 1));
    // Clip against view near and far before division (clip.z is the near-plane equation).
    if (a.z <= 0 && b.z <= 0) return 0;
    if (a.z < 0) a = lerp(a, b, -a.z / (b.z-a.z));
    if (b.z < 0) b = lerp(a, b, a.z / (a.z-b.z));
    if (b.z > b.w) b = lerp(a, b, (a.w-a.z) / ((b.z-b.w) + (a.w-a.z)));
    if (min(a.w,b.w) <= 0) return 0;
    float3 A = a.xyz/a.w, B = b.xyz/b.w;
    A.xy = (A.xy * 0.5 + 0.5) * size;
    B.xy = (B.xy * 0.5 + 0.5) * size;
    float3 D = B - A;
    float travel = max(abs(D.x), abs(D.y));
    if (travel < 1) {
#ifdef DUCT_OCEAN_MEDIUM
        // Normal incidence projects a finite air segment into a single texel.
        int2 cell=int2(A.xy);
        if(any(A.xy<0) || any(cell>=int2(size))) return 0;
        float z=SolidDepth(cell);
        if(z>=1-1e-6 || (z-A.z)*(z-B.z)>0) return 0;
        float2 uv=(cell+.5)/size;
        float3 X=SsrWorld(uv,z), Ng;
        float t=dot(X-start,R);
        if(t<=0 || !SolidNormal(cell,Ng)) return 0;
        return float4(uv,length(X-P),AboveWaterWeight(X,t)*smoothstep(.08,.25,dot(Ng,-R)));
#else
        return 0;
#endif
    }
    float epsilon = 0.001 / travel;
    uint w,h,levels;
    hizPyramid.GetDimensions(0,w,h,levels);
    int level = min(2, int(levels)-1);
    float t = 0, lastFront = -1;
    [loop] for (uint step = 0; step < uint(ocean.ssr.y) && t < 1; ++step) {
        float3 p = A + t * D;
        if (any(p.xy < 0) || any(p.xy >= size)) break;
        int shift = level + 1;
        int2 cell = int2(p.xy) >> shift;
        float2 edge = float2((cell + int2(D.x > 0, D.y > 0)) << shift);
        float2 dt = float2(abs(D.x) > 1e-7 ? (edge.x-p.x)/D.x : 2,
                           abs(D.y) > 1e-7 ? (edge.y-p.y)/D.y : 2);
        float exitT = min(1.0, t + max(0.0,min(dt.x,dt.y)));
        float exitZ = A.z + exitT * D.z;
        float minZ = level >= 0 ? hizPyramid.Load(int3(cell,level)) : SolidDepth(cell);
        if (max(p.z,exitZ) < minZ || (level < 0 && minZ >= 1-1e-6)) {
            lastFront = max(t, exitT-epsilon);
            t = exitT + epsilon;
            level = min(int(levels)-1, level+1);
            continue;
        }
        if (level >= 0) { --level; continue; }
        // At a full-resolution texel the receiver is constant. Also bracket a lateral
        // surface entry across the last pixel boundary, but never accept a distant silhouette.
        bool samePixel = (p.z-minZ)*(exitZ-minZ) <= 0;
        if (samePixel || (lastFront >= 0 && p.z >= minZ)) {
            float lo = samePixel ? t : lastFront, hi = samePixel ? exitT : t;
            bool front = !samePixel || p.z <= minZ;
            [unroll] for (uint k=0;k<4;++k) {
                float mid=(lo+hi)*0.5;
                float3 q=A+D*mid;
                bool s = SsrViewDepth(q.z) < SsrViewDepth(SolidDepth(int2(q.xy)));
                if (front == s) lo=mid; else hi=mid;
            }
            float3 qHit = A + hi * D;
            int2 hitCell = clamp(int2(qHit.xy), 0, int2(size) - 1);
            float hitDepth = SolidDepth(hitCell);
            float2 hitUv = (hitCell + 0.5) / size;
            float zs = SsrViewDepth(hitDepth);
            float err = abs(SsrViewDepth(qHit.z) - zs);
            float tau = clamp(0.06 + 0.025 * zs + 1.5 * footprint, 0.06, 1.5);
            if (hitDepth < 1 - 1e-6 && err < tau) {
                bool silhouette = false;
                if (!samePixel && err > 0.45 * tau) {
                    [unroll] for (uint j = 0; j < 4; ++j) {
                        int2 off = j < 2 ? int2(j == 0 ? 1 : -1, 0) : int2(0, j == 2 ? 1 : -1);
                        silhouette |= abs(SsrViewDepth(SolidDepth(hitCell + off)) - zs) >= tau;
                    }
                }
                float3 X = SsrWorld(hitUv, hitDepth), Ng;
                float normalWeight = SolidNormal(hitCell, Ng) ? smoothstep(0.08, 0.25, dot(Ng, -R)) : 1;
                if (!silhouette && normalWeight > 0) {
                    float waterWeight = AboveWaterWeight(X, length(X - P));
                    if (waterWeight > 0 && dot(X-P,R)>0)
                        return float4(hitUv, length(X - P), facing * normalWeight * waterWeight *
                                      (1 - smoothstep(0.65 * tau, tau, err)));
                }
            }
        }
        t = exitT + epsilon;
        lastFront = -1;
        level = 0;
    }
    return 0;
}
