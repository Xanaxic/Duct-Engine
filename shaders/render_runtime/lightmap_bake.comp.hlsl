#include "../common/lightmap_bake_constants.inc"

#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<LightmapBakeParameters> parameters : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint4> sceneData : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
RWStructuredBuffer<uint4> workData : register(u1, space0);

static const float Pi = 3.141592653589793;
static const float Far = 3.402823466e38;
static const float Eps = 1.1920928955078125e-7;
float Luminance(float3 v) { return dot(v, float3(.2126, .7152, .0722)); }
uint Size() { return parameters.control >> 16; }
uint Receiver() { return parameters.pairsReceiver >> 16; }

struct Surface {
    float3 p, ng;
    uint primitive;
};
struct Item {
    Surface surface;
    float3 nref;
    float footprint;
    uint receiver, chart;
    bool valid;
};
Item ReadItem(uint i) {
    uint a = parameters.items + 4*i;
    uint4 p = workData[a], g = workData[a+1], n = workData[a+2], s = workData[a+3];
    Item item;
    item.surface.p = asfloat(p.xyz);
    item.surface.primitive = p.w;
    item.surface.ng = asfloat(g.xyz);
    item.nref = asfloat(n.xyz);
    if (dot(item.nref,item.nref) == 0) item.nref = item.surface.ng;
    item.footprint = asfloat(s.x);
    item.receiver = g.w;
    item.chart = n.w;
    item.valid = s.y != 0 && g.w == Receiver();
    return item;
}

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

bool IntersectBox(Ray r, float3 lo, float3 hi, float limit, out float nearT) {
    float farT = limit;
    nearT = 0;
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
bool ShearedHit(float3 a, float3 b, float3 c, float3 d, bool shadow, out float t) {
    t = 0;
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
    return true;
}

// Only the emitting triangle starts at o'. For every OTHER primitive, testing from
// P covers both [P,o'] and the rest of the same ray without a second tree walk.
bool IntersectTriangle(uint tri, Ray r, float limit, bool shadow, out float t) {
    uint base = sceneData[0].z + tri*7;
    float3 p0 = asfloat(sceneData[base].xyz), p1 = asfloat(sceneData[base+1].xyz);
    uint4 last = sceneData[base+2];
    float3 p2 = asfloat(last.xyz);
    bool self = last.w == r.primitive;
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
    t = 0;
    if (abs(det) > edgeBand && min(abs(u),min(abs(v),abs(w))) > edgeBand) {
        if (det > 0 ? min(u,min(v,w)) < 0 : max(u,max(v,w)) > 0) return false;
        t = depth/det;
    } else if (!ShearedHit(p0-origin,p1-origin,p2-origin,r.d,shadow,t)) {
        return false;
    }
    // The near interval is closed for all other geometry, including exact corner contact.
    if (t < 0 || (self && t == 0)) return false;
    if (self) t += r.bias;
    return t < limit;
}

bool Trace(Ray r, float limit, bool shadow, out uint tri, out float hitT) {
    uint4 geometry = sceneData[0];
    tri = 0xffffffffu; hitT = limit;
    if (geometry.y == 0) return false;
    uint stack[64], top = 0, node = 0;
    [loop] for (;;) {
        uint a = geometry.x + 2*node;
        uint4 lo = sceneData[a], hi = sceneData[a+1];
        if ((hi.w & 0x80000000u) != 0) {
            uint count = hi.w & 0x7fffffffu;
            for (uint i = 0; i < count; ++i) {
                float t;
                if (IntersectTriangle(lo.w+i,r,hitT,shadow,t)) {
                    tri = lo.w+i; hitT = t;
                    if (shadow) return true;
                }
            }
        } else {
            uint l = geometry.x + 2*lo.w, h = geometry.x + 2*hi.w;
            float tl, tr;
            bool left = IntersectBox(r,asfloat(sceneData[l].xyz),asfloat(sceneData[l+1].xyz),hitT,tl);
            bool right = IntersectBox(r,asfloat(sceneData[h].xyz),asfloat(sceneData[h+1].xyz),hitT,tr);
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
    return tri != 0xffffffffu;
}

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
    const int n = DUCT_LM_SKY_SIZE;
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
    float2 coord = (ProjectSky(d,face)+1)*(.5*DUCT_LM_SKY_SIZE)-.5;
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
uint LaneKey(uint texel, uint pair, uint lane) {
    return Mix(Mix(Mix(Receiver()) ^ texel) ^ ((pair << 2) | lane));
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
    uint kind = extra.y & 0x7fffffffu;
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
float3 Direct(Surface surf, float3 n, uint key, uint bounce, uint bakedCount, out float3 wi) {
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
    uint tri; float t;
    if (Trace(Spawn(surf,wi),ls.limit,true,tri,t)) return 0;
    return ls.energy*(cosine*count);
}

// Cosine sampling at the receiver estimates pi*Li; secondary Lambertian factors
// are rho (continuation) and rho/pi (NEE). The receiver's own material is not applied.
float3 Continuation(Item root, uint key, out float3 firstWi) {
    firstWi = CosineDirection(root.nref,key,0);
    if (dot(root.surface.ng,firstWi) <= 0) return 0;
    Ray ray = Spawn(root.surface,firstWi);
    float3 beta = 1, energy = 0;
    [loop] for (uint b = 1; b <= 4; ++b) {
        uint tri; float t;
        if (!Trace(ray,Far,false,tri,t)) {
            energy += Pi*beta*Sky(ray.d);
            break;
        }
        uint a = sceneData[0].z+7*tri, mat = sceneData[1].x+2*sceneData[a].w;
        uint4 rhoFlags = sceneData[mat];
        Surface hit;
        hit.primitive = sceneData[a+2].w;
        hit.p = ray.p+t*ray.d;
        hit.ng = asfloat(sceneData[a+6].xyz);
        if (dot(hit.ng,ray.d) >= 0) {
            if ((rhoFlags.w & 1u) == 0) break;
            hit.ng = -hit.ng;
        }
        energy += Pi*beta*asfloat(sceneData[mat+1].xyz);
        if (b == 4) break; // terminal emitter or sky after three secondary scatterings
        beta *= asfloat(rhoFlags.xyz);
        if (!any(beta > 0)) break;
        float3 wi;
        energy += beta*Direct(hit,hit.ng,key,b,0,wi);
        if (b >= 2) {
            float p = clamp(max(beta.x,max(beta.y,beta.z)),.1,.95);
            if (Random(key,b,5) >= p) break;
            beta /= p;
        }
        ray = Spawn(hit,CosineDirection(hit.ng,key,b));
    }
    return energy;
}

struct Signal {
    float3 energy, moment;
    float variance;
};
Signal LoadSignal(uint base, uint i) {
    float4 e = asfloat(workData[base+2*i]);
    Signal s;
    s.energy = e.rgb; s.variance = e.w; s.moment = asfloat(workData[base+2*i+1].xyz);
    return s;
}
void StoreSignal(uint base, uint i, Signal s) {
    workData[base+2*i] = asuint(float4(s.energy,s.variance));
    workData[base+2*i+1] = asuint(float4(s.moment,0));
}
void TraceBatch(uint i) {
    Item root = ReadItem(i);
    if (!root.valid) return;
    uint start = parameters.pairRange & 65535u, end = start+(parameters.pairRange >> 16);
    uint a = parameters.accum+2*i, total = parameters.pairsReceiver & 65535u;
    precise float4 sum = 0;
    precise float3 moment = 0;
    uint count = 0;
    if (start != 0) {
        sum = asfloat(workData[a]);
        uint4 m = workData[a+1];
        moment = asfloat(m.xyz); count = m.w;
    }
    uint baked = BakedLightCount();
    [loop] for (uint pair = start; pair < end; ++pair) {
        float3 directWi, w0, w1;
        float3 c = Direct(root.surface,root.nref,LaneKey(i,pair,2),0,baked,directWi);
        float3 c0 = Continuation(root,LaneKey(i,pair,0),w0);
        float3 c1 = Continuation(root,LaneKey(i,pair,1),w1);
        float3 e = c+.5*(c0+c1);
        float y = Luminance(e);
        sum += float4(e,y*y);
        moment += Luminance(c)*(directWi-(2.0/3.0)*root.nref)
                + .5*(Luminance(c0)-Luminance(c1))*(w0-w1);
        ++count;
    }
    workData[a] = asuint(sum);
    workData[a+1] = uint4(asuint(moment),count);
    if (count == total) {
        Signal s;
        s.energy = sum.xyz/count;
        s.moment = moment/count;
        float y = Luminance(s.energy);
        s.variance = count > 1 ? max(sum.w-count*y*y,0)/(float(count)*(count-1)) : 0;
        StoreSignal(parameters.ping,i,s);
    }
}

static const float Kernel[5] = {1,4,6,4,1};
void Denoise(uint2 pixel, uint i) {
    uint stepSize = (parameters.control >> 8) & 255u;
    uint src = stepSize == 2 ? parameters.pong : parameters.ping;
    uint dst = stepSize == 2 ? parameters.ping : parameters.pong;
    Item center = ReadItem(i);
    if (!center.valid) { StoreSignal(dst,i,(Signal)0); return; }
    Signal origin = LoadSignal(src,i);
    if (center.footprint <= 0) { StoreSignal(dst,i,origin); return; }
    float sumW = 36, sumWV = 36*36*origin.variance;
    float3 sumE = 36*origin.energy, sumM = 36*origin.moment;
    float yc = Luminance(origin.energy);
    [loop] for (int dy = -2; dy <= 2; ++dy) {
        [loop] for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int2 q = int2(pixel)+int(stepSize)*int2(dx,dy);
            if (any(q < 0) || any(q >= int(Size()))) continue;
            uint j = uint(q.y)*Size()+uint(q.x);
            Item other = ReadItem(j);
            if (!other.valid || other.chart != center.chart ||
                other.receiver != center.receiver || other.footprint <= 0) continue;
            Signal tap = LoadSignal(src,j);
            float3 delta = center.surface.p-other.surface.p;
            float kh = float(stepSize)*max(center.footprint,other.footprint);
            float dyLum = Luminance(tap.energy)-yc;
            float exponent = dot(delta,delta)/(2*kh*kh)
                           + dyLum*dyLum/(2*(origin.variance+tap.variance+1e-8));
            float w = Kernel[dx+2]*Kernel[dy+2]
                    * pow(max(0,dot(center.surface.ng,other.surface.ng)),32)*exp(-exponent);
            sumW += w; sumWV += w*w*tap.variance;
            sumE += w*tap.energy; sumM += w*tap.moment;
        }
    }
    Signal result;
    result.energy = sumE/sumW; result.moment = sumM/sumW; result.variance = sumWV/(sumW*sumW);
    StoreSignal(dst,i,result);
}
void Encode(uint i) {
    uint a = parameters.ping+2*i;
    Item item = ReadItem(i);
    float4 l0 = 0, l1 = 0;
    if (item.valid) {
        Signal s = LoadSignal(parameters.pong,i);
        l0 = float4(s.energy,1);
        float y = Luminance(s.energy);
        if (y > 0 && length(s.moment) > 1e-6*y) {
            float3 m = s.moment/y+(2.0/3.0)*item.nref;
            float len = length(m);
            if (len > 0) l1.xyz = saturate(3*len-2)*(m/len);
        }
    }
    workData[a] = asuint(l0);
    workData[a+1] = asuint(l1);
}
bool ValidDonor(uint i) {
    uint a = parameters.items+4*i;
    return workData[a+3].y != 0 && workData[a+1].w == Receiver();
}
uint Donor(uint2 pixel) {
    uint i = pixel.y*Size()+pixel.x;
    if (ValidDonor(i)) return i;
    uint best = 0xffffffffu, bestSq = 9;
    [loop] for (int y = -2; y <= 2; ++y) {
        [loop] for (int x = -2; x <= 2; ++x) {
            int2 p = int2(pixel)+int2(x,y);
            if (any(p < 0) || any(p >= int(Size()))) continue;
            uint j = uint(p.y)*Size()+uint(p.x);
            uint d2 = uint(x*x+y*y);
            if ((d2 < bestSq || (d2 == bestSq && j < best)) && ValidDonor(j)) {
                best = j; bestSq = d2;
            }
        }
    }
    return best;
}
uint2 HalfPixel(uint4 bits) {
    // Classify IEEE exponent bits before any fast-math float operation.
    uint4 h;
    [unroll] for (uint c = 0; c < 4; ++c)
        h[c] = (bits[c] & 0x7f800000u) == 0x7f800000u
            ? 0x7e00u : f32tof16(clamp(asfloat(bits[c]),-65504,65504));
    return h.xz | (h.yw << 16);
}
void ReadPacked(uint2 pixel, out uint2 upper, out uint2 lower) {
    upper = lower = 0;
    uint j = Donor(pixel);
    if (j != 0xffffffffu) {
        uint a = parameters.ping+2*j;
        upper = HalfPixel(workData[a]); lower = HalfPixel(workData[a+1]);
    }
}
void DilateAndPack(uint2 pixel) {
    if (pixel.x & 1u) return;
    uint2 a, b, c, d;
    ReadPacked(pixel,a,b);
    ReadPacked(pixel+uint2(1,0),c,d);
    // A single owner per uint4: no component races with neighboring invocations.
    uint word = (pixel.y*parameters.rowPitchUints+2*pixel.x)/4;
    workData[parameters.upper+word] = uint4(a,c);
    workData[parameters.lower+word] = uint4(b,d);
}
[numthreads(DUCT_LM_GROUP_SIZE,DUCT_LM_GROUP_SIZE,1)]
void main(uint3 groupPixel : SV_DispatchThreadID) {
    uint2 extent = uint2(parameters.tileExtent & 65535u,parameters.tileExtent >> 16);
    if (any(groupPixel.xy >= extent)) return;
    uint2 pixel = groupPixel.xy+uint2(parameters.tileOrigin & 65535u,parameters.tileOrigin >> 16);
    if (any(pixel >= Size())) return;
    uint i = pixel.y*Size()+pixel.x;
    switch (parameters.control & 255u) {
        case DUCT_LM_TRACE_BATCH: TraceBatch(i); break;
        case DUCT_LM_DENOISE_ATROUS: Denoise(pixel,i); break;
        case DUCT_LM_ENCODE_DIRECTION: Encode(i); break;
        case DUCT_LM_DILATE_AND_PACK: DilateAndPack(pixel); break;
    }
}
