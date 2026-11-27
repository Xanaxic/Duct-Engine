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
// Deterministic eligibility: a rectangle uses distance to the emitting face,
// not the distance to its randomly chosen area position.
float LocalLightWindow(uint a, float3 position) {
    const float4 pos = asfloat(sceneData[a]), axis = asfloat(sceneData[a+1]);
    const uint4 extra = sceneData[a+3];
    const uint kind = extra.y & 3u;
    const float3 delta = pos.xyz-position;
    if (kind == 2) {
        const float3 lx = Rotate(axis,float3(1,0,0)), ly = Rotate(axis,float3(0,1,0));
        const float h = dot(-delta,Rotate(axis,float3(0,0,1)));
        if (h <= 0) return 0;
        const float2 extent = asfloat(extra.xz);
        const float2 closest = max(abs(float2(dot(delta,lx),dot(delta,ly)))-.5*extent,0);
        const float range = asfloat(extra.w);
        const float rr = (dot(closest,closest)+h*h)/(range*range);
        if (rr >= 1) return 0;
        const float window = 1-rr*rr;
        return window*window;
    }

    const float d2 = dot(delta,delta), range2 = pos.w*pos.w;
    if (d2 <= 0 || d2 >= range2) return 0;
    float angular = 1;
    if (kind == 1) {
        const float c = dot(-delta/sqrt(d2),axis.xyz), inner = asfloat(extra.x);
        angular = inner <= axis.w ? (c >= axis.w ? 1 : 0) : saturate((c-axis.w)/(inner-axis.w));
    }
    const float rr = d2/range2, window = max(1-rr*rr,0);
    return window*window*angular*angular;
}

LightSample SampleLocal(uint a, Surface surf, float window, uint key, uint bounce) {
    LightSample ls;
    const float4 pos = asfloat(sceneData[a]), axis = asfloat(sceneData[a+1]);
    const float4 power = asfloat(sceneData[a+2]);
    const uint4 extra = sceneData[a+3];
    float3 delta = pos.xyz-surf.p;
    if ((extra.y & 3u) == 2u) {
        const float3 lx = Rotate(axis,float3(1,0,0)), ly = Rotate(axis,float3(0,1,0));
        const float h = dot(-delta,Rotate(axis,float3(0,0,1)));
        const float2 extent = asfloat(extra.xz);
        // Decorrelate the area positions of co-evaluated lights.
        const uint lightKey = Mix(key ^ Mix(a - sceneData[2].x));
        delta += lx*((Random(lightKey,bounce,1)-.5)*extent.x)
               + ly*((Random(lightKey,bounce,2)-.5)*extent.y);
        const float d2 = dot(delta,delta);
        ls.limit = sqrt(d2);
        ls.wi = delta / ls.limit;
        // Uniform area PDF: A*cos(light)/d^2; receiver cosine is applied below.
        ls.energy = power.rgb * (power.w*window * extent.x*extent.y * (h/ls.limit)/d2);
    } else {
        const float d2 = dot(delta,delta);
        ls.limit = sqrt(d2);
        ls.wi = delta / ls.limit;
        ls.energy = power.rgb*(power.w*window/max(d2,.0001));
    }
    return ls;
}

float EligibleLocalWindow(uint address, Surface surf, uint bounce) {
    if (bounce == 0 && (sceneData[address+3].y >> 31) == 0) return 0;
    return LocalLightWindow(address,surf.p);
}

float3 VisibleLight(LightSample light, Surface surf, float3 n, uint participationMask) {
    const float cosine = max(dot(n,light.wi),0);
    if (dot(surf.ng,light.wi) <= 0 || cosine == 0 || !any(light.energy > 0)) return 0;
    const Ray ray = Spawn(surf,light.wi);
    if (TraceAnyHit(ray,MakeRayBakePolicy(ray,light.limit,participationMask))) return 0;
    return light.energy*cosine;
}

// Irradiance and its uncentered luminance-weighted direction. The receiver at
// bounce zero sees only baked local emitters; the sun is counted at secondary surfaces.
float3 Direct(Surface surf, float3 n, uint key, uint bounce, uint participationMask,
              out float3 directionMoment) {
    const uint4 local = sceneData[2], materials = sceneData[1];
    const uint dirBase = materials.z;
    float3 energy = 0;
    directionMoment = 0;
    if (bounce != 0 && materials.w != 0 && sceneData[dirBase+1].w != 0) {
        const float4 direction = asfloat(sceneData[dirBase]);
        LightSample sun;
        sun.wi = normalize(direction.xyz);
        sun.energy = asfloat(sceneData[dirBase+1].xyz)*max(0,direction.w);
        sun.limit = Far;
        const float3 contribution = VisibleLight(sun,surf,n,participationMask);
        energy += contribution;
        directionMoment += Luminance(contribution)*sun.wi;
    }

    uint count = 0;
    uint addresses[4];
    float windows[4];
    [loop] for (uint j = 0; j < local.y; ++j) {
        const uint address = local.x+4*j;
        const float window = EligibleLocalWindow(address,surf,bounce);
        if (window == 0) continue;
        if (count < 4) {
            addresses[count] = address;
            windows[count] = window;
        }
        ++count;
    }

    if (count > 4) {
        uint ordinal = Choose(key,bounce,count);
        [loop] for (uint j = 0; j < local.y; ++j) {
            const uint address = local.x+4*j;
            const float window = EligibleLocalWindow(address,surf,bounce);
            if (window == 0) continue;
            if (ordinal == 0) {
                const LightSample light = SampleLocal(address,surf,window,key,bounce);
                const float3 contribution = VisibleLight(light,surf,n,participationMask)*count;
                energy += contribution;
                directionMoment += Luminance(contribution)*light.wi;
                break;
            }
            --ordinal;
        }
    } else {
        [loop] for (uint i = 0; i < count; ++i) {
            const LightSample light = SampleLocal(addresses[i],surf,windows[i],key,bounce);
            const float3 contribution = VisibleLight(light,surf,n,participationMask);
            energy += contribution;
            directionMoment += Luminance(contribution)*light.wi;
        }
    }
    return energy;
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
#ifdef DUCT_LIGHTMAP_BAKE_RECEIVER
        hit.reverseTwin = DUCT_RAY_BAKE_NO_AUX;
#endif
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
        float3 unusedMoment;
        energy += beta*Direct(hit,hit.ng,key,b,participationMask,unusedMoment)*(radianceScale/Pi);
        ray = Spawn(hit,CosineDirection(hit.ng,key,b));
    }
    return energy;
}

float3 ContinueAlong(Surface root, float3 firstWi, uint key, uint participationMask) {
    if (dot(root.ng,firstWi) <= 0) return 0;
    return TraceTransport(Spawn(root,firstWi),key,participationMask,Pi);
}
