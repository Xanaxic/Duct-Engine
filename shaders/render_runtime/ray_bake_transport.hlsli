static const float3 FaceAxis[6] = {float3(1,0,0),float3(-1,0,0),float3(0,1,0),
    float3(0,-1,0),float3(0,0,1),float3(0,0,-1)};
static const float3 FaceRight[6] = {float3(0,0,-1),float3(0,0,1),float3(1,0,0),
    float3(1,0,0),float3(1,0,0),float3(-1,0,0)};
static const float3 FaceUp[6] = {float3(0,1,0),float3(0,1,0),float3(0,0,-1),
    float3(0,0,1),float3(0,1,0),float3(0,1,0)};
float2 ProjectSky(float3 d, out uint f) {
    float3 a = abs(d);
    f = a.x >= a.y && a.x >= a.z ? (d.x >= 0 ? 0 : 1) :
        a.y >= a.z ? (d.y >= 0 ? 2 : 3) : (d.z >= 0 ? 4 : 5);
    return float2(dot(d,FaceRight[f]),-dot(d,FaceUp[f])) / max(a.x,max(a.y,a.z));
}
float3 SkyTap(uint face, int2 p) {
    const int n = DUCT_RAY_BAKE_SKY_SIZE;
    if (any(p < 0) || any(p >= n)) {
        float2 uv = (p+.5)*(2.0/n)-1;
        float3 d = FaceAxis[face]+uv.x*FaceRight[face]-uv.y*FaceUp[face];
        float2 dst = ProjectSky(d,face);
        p = clamp(int2((dst+1)*(.5*n)),0,n-1);
    }
    uint i = (face*n+uint(p.y))*n+uint(p.x);
    uint4 word = sceneData[sceneData[2].z+i/2];
    uint2 rgba = (i & 1) ? word.zw : word.xy;
    return f16tof32(uint3(rgba.x & 65535u,rgba.x >> 16,rgba.y & 65535u));
}
float3 Sky(float3 d) {
    uint face;
    float2 coord = (ProjectSky(d,face)+1)*(.5*DUCT_RAY_BAKE_SKY_SIZE)-.5;
    int2 p = int2(floor(coord));
    float2 f = frac(coord);
    float3 a=SkyTap(face,p), b=SkyTap(face,p+int2(1,0));
    float3 c=SkyTap(face,p+int2(0,1)), e=SkyTap(face,p+1);
    // Difference form preserves a uniform sky exactly at all directions.
    precise float3 upper = a+(b-a)*f.x, lower = c+(e-c)*f.x;
    return upper+(lower-upper)*f.y;
}

uint Mix(uint x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
uint Counter(uint key, uint bounce, uint dimension) {
    return Mix(key ^ Mix((bounce << 8) | dimension));
}
float Random(uint key, uint bounce, uint dim) {
    return (Counter(key,bounce,dim) >> 8) * (1.0/16777216.0);
}
uint Choose(uint key, uint bounce, uint count) {
    // Drop the short residue interval rather than biasing light selection by a modulo.
    uint x = Counter(key,bounce,0), drop = (0u-count) % count;
    for (uint n = 1; x < drop; ++n) x = Mix(Counter(key,bounce,0) + n);
    return x % count;
}
float3 CosineDirection(float3 n, uint key, uint bounce) {
    float u = Random(key,bounce,3), phi = (2*Pi)*Random(key,bounce,4);
    float3 x = normalize(cross(abs(n.z) < .8 ? float3(0,0,1) : float3(1,0,0), n));
    float sn, cs; sincos(phi,sn,cs);
    return normalize((x*cs + cross(n,x)*sn)*sqrt(u) + n*sqrt(1-u));
}
float3 Rotate(float4 q, float3 v) {
    return v + 2*cross(q.xyz,cross(q.xyz,v) + q.w*v);
}

struct LightSample {
    float3 wi, energy;
    float limit;
};
LightSample SampleLocal(uint a, Surface surf, uint key, uint bounce) {
    LightSample ls = (LightSample)0;
    float4 pos = asfloat(sceneData[a]), axis = asfloat(sceneData[a+1]);
    float4 power = asfloat(sceneData[a+2]);
    uint4 extra = sceneData[a+3];
    uint kind = extra.y & 3u;
    float3 delta = pos.xyz-surf.p;
    if (kind == 2) {
        float3 lx = Rotate(axis,float3(1,0,0)), ly = Rotate(axis,float3(0,1,0));
        float h = dot(-delta,Rotate(axis,float3(0,0,1)));
        float2 extent = asfloat(extra.xz);
        float2 closest = max(abs(float2(dot(delta,lx),dot(delta,ly)))-.5*extent,0);
        float range = asfloat(extra.w);
        float rr = (dot(closest,closest)+h*h)/(range*range);
        if (h <= 0 || rr >= 1) return ls;
        delta += lx*((Random(key,bounce,1)-.5)*extent.x)
               + ly*((Random(key,bounce,2)-.5)*extent.y);
        float d2 = dot(delta,delta);
        ls.limit = sqrt(d2);
        ls.wi = delta / ls.limit;
        float window = 1-rr*rr;
        // Uniform area PDF: A*cos(light)/d^2; cosine of the receiver is applied below.
        ls.energy = power.rgb * (power.w*window*window * extent.x*extent.y * (h/ls.limit)/d2);
    } else {
        float d2 = dot(delta,delta), range2 = pos.w*pos.w;
        if (d2 <= 0 || d2 >= range2) return ls;
        ls.limit = sqrt(d2);
        ls.wi = delta / ls.limit;
        float angular = 1;
        if (kind == 1) {
            float c = dot(-ls.wi,axis.xyz), inner = asfloat(extra.x);
            angular = inner <= axis.w ? (c >= axis.w ? 1 : 0) : saturate((c-axis.w)/(inner-axis.w));
            angular *= angular;
        }
        float rr = d2/range2, window = max(1-rr*rr,0);
        ls.energy = power.rgb*(power.w*window*window*angular/max(d2,.0001));
    }
    return ls;
}

uint BakedLightCount() {
    uint4 local = sceneData[2];
    uint count = 0;
    for (uint j = 0; j < local.y; ++j) count += sceneData[local.x+4*j+3].y >> 31;
    return count;
}
// Returns incident irradiance, not outgoing diffuse radiance. Selection probability is 1/K.
// The Lightmap receiver at bounce zero sees only explicitly baked local emitters;
// secondary surfaces see all active local emitters and the effective directional light.
float3 Direct(Surface surf, float3 n, uint key, uint bounce, uint bakedCount,
               uint participationMask, out float3 wi) {
    uint4 local = sceneData[2], materials = sceneData[1];
    uint dirBase = materials.z;
    bool sun = materials.w != 0 && sceneData[dirBase+1].w != 0;
    uint count = bounce == 0 ? bakedCount : local.y + uint(sun);
    wi = 0;
    if (!count) return 0;
    uint index = Choose(key,bounce,count);
    LightSample ls;
    if (bounce > 0 && index == local.y) {
        float4 direction = asfloat(sceneData[dirBase]);
        ls.wi = normalize(direction.xyz);
        ls.energy = asfloat(sceneData[dirBase+1].xyz)*max(0,direction.w);
        ls.limit = Far;
    } else {
        if (bounce == 0) {
            for (uint j = 0; j < local.y; ++j) {
                if ((sceneData[local.x+4*j+3].y >> 31) == 0) continue;
                if (index == 0) { index = j; break; }
                --index;
            }
        }
        ls = SampleLocal(local.x+4*index,surf,key,bounce);
    }
    wi = ls.wi;
    float cosine = max(dot(n,wi),0);
    if (dot(surf.ng,wi) <= 0 || cosine == 0 || !any(ls.energy > 0)) return 0;
    Ray ray = Spawn(surf,wi);
    if (TraceAnyHit(ray,MakeRayBakePolicy(ray,ls.limit,participationMask))) return 0;
    return ls.energy*(cosine*count);
}

// Probe roots request radiance; a cosine-sampled Lightmap root estimates pi times radiance.
float3 TraceTransport(Ray ray, uint key, uint participationMask, float radianceScale) {
    float3 beta = 1, energy = 0;
    [loop] for (uint b = 1; b <= 4; ++b) {
        RayBakeHit candidate;
        if (!TraceClosest(ray,MakeRayBakePolicy(ray,Far,participationMask),candidate)) {
            energy += radianceScale*beta*Sky(ray.d);
            break;
        }
        uint mat = sceneData[1].x+2*candidate.materialId;
        uint4 rhoFlags = sceneData[mat];
        Surface hit;
        hit.primitive = candidate.primitiveId;
        hit.p = ray.p+candidate.t*ray.d;
        hit.ng = candidate.ng;
        if (!candidate.frontFace) {
            if ((rhoFlags.w & 1u) == 0) break;
            hit.ng = -hit.ng;
        }
        energy += radianceScale*beta*asfloat(sceneData[mat+1].xyz);
        if (b == 4) break; // terminal emitter or sky after three secondary scatterings
        beta *= asfloat(rhoFlags.xyz);
        if (!any(beta > 0)) break;
        float3 wi;
        energy += beta*Direct(hit,hit.ng,key,b,0,participationMask,wi)*(radianceScale/Pi);
        if (b >= 2) {
            float p = clamp(max(beta.x,max(beta.y,beta.z)),.1,.95);
            if (Random(key,b,5) >= p) break;
            beta /= p;
        }
        ray = Spawn(hit,CosineDirection(hit.ng,key,b));
    }
    return energy;
}

float3 Continuation(Surface root, float3 nref, uint key, uint participationMask,
                    out float3 firstWi) {
    firstWi = CosineDirection(nref,key,0);
    if (dot(root.ng,firstWi) <= 0) return 0;
    return TraceTransport(Spawn(root,firstWi),key,participationMask,Pi);
}
