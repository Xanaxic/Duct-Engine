static const uint Directions = DUCT_PROBE_DIRECTION_COUNT;
static const uint Moments = DUCT_PROBE_MOMENT_COUNT;
static const uint NoIndex = 0xffffffffu;

struct Probe {
    float3 anchor;
    float spacingMin, dmax;
    float4 offsetValid;
    uint key, localIndex, gridIndex;
    bool interior;
};

Probe LoadProbe(uint slot) {
    const uint4 identity = workData[parameters.slotBase + 3 * slot];
    const uint grid = parameters.gridBase + 4 * identity.x;
    const float4 bounds = asfloat(workData[grid]);
    const float3 spacing = asfloat(workData[grid + 1].xyz);
    const uint3 counts = workData[grid + 2].xyz + 2;
    const uint i = identity.y;
    const uint3 cell = uint3(i % counts.x, (i / counts.x) % counts.y, i / (counts.x * counts.y));
    const uint4 id = workData[grid + 3];
    Probe p;
    p.gridIndex = identity.x;
    p.localIndex = i;
    p.anchor = bounds.xyz + (float3(cell) - 0.5) * spacing;
    p.spacingMin = min(spacing.x, min(spacing.y, spacing.z));
    p.dmax = bounds.w;
    p.offsetValid = asfloat(workData[parameters.slotBase + 3 * slot + 1]);
    p.anchor += p.offsetValid.xyz;
    p.key = Mix(Mix(id.x) ^ Mix(id.y + 0x9e3779b9u) ^ Mix(id.z + 0xa511e9b3u) ^
                Mix(id.w + 0x63d83595u) ^ Mix(i));
    p.interior = identity.z != NoIndex;
    return p;
}

// Each block is independently rotated. Relocation uses antithetic directions in pairs.
float3 SphericalDirection(uint key, uint index, bool paired) {
    const uint block = index / (paired ? 64u : 32u);
    const uint lane = index % (paired ? 64u : 32u);
    const uint j = paired ? lane / 2 : lane;
    const float z = 1 - 2 * (j + 0.5) / 32.0;
    const float angle = 2 * Pi * frac(j * .6180339887498949);
    const float r = sqrt(max(0, 1 - z*z));
    float sn, cs;
    sincos(angle, sn, cs);
    const uint seed = Mix(key ^ Mix(block));
    const float u = Random(seed, 0, 27);
    float s0, c0, s1, c1;
    sincos(2 * Pi * Random(seed, 0, 28), s0, c0);
    sincos(2 * Pi * Random(seed, 0, 29), s1, c1);
    const float4 q = float4(sqrt(1-u) * float2(s0,c0), sqrt(u) * float2(s1,c1));
    const float3 d = Rotate(q, float3(r*cs, r*sn, z));
    return paired && (lane & 1u) ? -d : d;
}

float3 OctVector(float2 uv) {
    const float2 xy = 2*uv - 1;
    float3 v = float3(xy, 1 - abs(xy.x) - abs(xy.y));
    if (v.z < 0) v.xy = (1 - abs(v.yx)) * float2(xy.x < 0 ? -1 : 1, xy.y < 0 ? -1 : 1);
    return v;
}

uint2 FoldOct(uint2 p, uint n) {
    const bool bx = p.x == 0 || p.x == n+1, by = p.y == 0 || p.y == n+1;
    if (bx && by) return uint2(p.x == 0 ? n : 1, p.y == 0 ? n : 1);
    if (bx) return uint2(p.x == 0 ? 1 : n, n+1-p.y);
    if (by) return uint2(n+1-p.x, p.y == 0 ? 1 : n);
    return p;
}

float3 OctDirection(uint cell, uint dim) {
    return normalize(OctVector((float2(cell % dim, cell / dim) + .5) / dim));
}

float2 GeometryUv(Probe p, uint index, uint samples) {
    const uint cell = index / samples, i = index % samples;
    // The prefix takes one stratum from each quadrant. In Final the other three
    // strata follow, without replacing the direction in any of the first four.
    const uint2 quadrant = uint2(i & 1u, (i >> 1) & 1u);
    const uint2 base = uint2(quadrant.x ^ ((cell + quadrant.y) & 1u),
                             quadrant.y ^ (((cell >> 1) + quadrant.x) & 1u));
    const uint2 subcell = 2*quadrant + (base ^ uint2((i >> 2) & 1u, (i >> 3) & 1u));
    const uint key = Mix(p.key ^ Mix(cell) ^ Mix(i + 0xadc4u));
    const float2 jitter = float2(Random(key,0,30), Random(key,0,31));
    return (float2(cell % 14u, cell / 14u) + (subcell + jitter) * .25) / 14.0;
}

float3 CubeFootprint(uint index, uint size, out float weight) {
    const uint tap = index % 4;
    uint face;
    const float2 q = (ProjectSky(OctDirection(index / 4, 6), face) + 1) * (.5 * size) - .5;
    int2 texel = int2(floor(q)) + int2(tap & 1, tap >> 1);
    const float2 t = frac(q);
    weight = (tap & 1 ? t.x : 1-t.x) * (tap & 2 ? t.y : 1-t.y);
    if (any(texel < 0) || any(texel >= int(size))) {
        const float2 uv = 2*(texel + .5) / size - 1;
        const float2 uv2 = ProjectSky(FaceAxis[face] + FaceRight[face]*uv.x - FaceUp[face]*uv.y,
                                      face);
        texel = clamp(int2((uv2+1)*(.5*size)), 0, int(size)-1);
    }
    const float2 uv = 2*(texel + .5) / size - 1;
    return normalize(FaceAxis[face] + FaceRight[face]*uv.x - FaceUp[face]*uv.y);
}

static const uint ProbeMiss = 0, ProbeFront = 1, ProbeBack = 2, ProbePaired = 3;

uint TraceProbePlacement(Ray ray, RayBakePolicy policy, out RayBakeHit hit) {
    if (!TraceRay(ray, policy, RayPlacement, 0, hit))
        return ProbeMiss;

    // A coincident opposite winding is ambiguous, not a front-facing exit.
    // Check either initial winding; native traversal can prune equal-distance candidates.
    policy.tMax = min(policy.tMax, PlacementCounterfaceLimit(ray, hit));
    RayBakeHit opposite;
    if (TraceRay(ray, policy, RayCounterface, PlacementPlane(hit), opposite))
        return ProbePaired;
    return hit.frontFace ? ProbeFront : ProbeBack;
}

void TraceProbe(uint slot, uint index, Probe p, bool geometry) {
    const uint samples = parameters.tier == 0 ? 4u : 16u;
    float3 direction;
    float weight = 1;
    const uint baseCount = Moments * samples;
    if (!geometry) {
        direction = SphericalDirection(p.key, index, true);
    } else if (index >= baseCount) {
        direction = CubeFootprint(index - baseCount, parameters.tier == 0 ? 32u : 64u, weight);
    } else {
        const float3 v = OctVector(GeometryUv(p, index, samples));
        const float invLength = rsqrt(dot(v,v));
        direction = v * invLength;
        weight = (4.0 / baseCount) * invLength * invLength * invLength;
    }
    const Ray ray = SpawnAtProbe(p.anchor, direction);
    RayBakeHit hit;
    const RayBakePolicy policy = MakeRayBakePolicy(ray, Far, DUCT_RAY_BAKE_PROBE);
    uint face;
    if (geometry)
        face = TraceClosest(ray, policy, hit) ? (hit.frontFace ? ProbeFront : ProbeBack)
                                              : ProbeMiss;
    else
        face = TraceProbePlacement(ray, policy, hit);
    const float distance = face == ProbeMiss ? (geometry ? 1.0 : Far)
                                           : (geometry ? min(hit.t / p.dmax, 1.0) : hit.t);
    workData[parameters.hitBase + parameters.sampleStride * slot + index] =
        uint4(asuint(distance), face, asuint(weight), 0);
}

groupshared uint4 reduction[DUCT_PROBE_THREADS];
groupshared float4 values[DUCT_PROBE_THREADS];

uint ChooseSample(uint4 a, uint4 b, uint i, bool largest) {
    const uint first = a[i], second = b[i];
    if (first == NoIndex) return second;
    if (second == NoIndex) return first;
    const uint base = parameters.hitBase + parameters.sampleStride * a.w;
    const float da = asfloat(workData[base + first].x), db = asfloat(workData[base + second].x);
    if (da == db) return min(first, second);
    return (largest ? da > db : da < db) ? first : second;
}

void RelocationStats(uint slot, uint lane, Probe p, bool revalidate) {
    const uint base = parameters.hitBase + parameters.sampleStride * slot;
    uint4 indices = uint4(NoIndex, NoIndex, NoIndex, slot);
    uint back = 0;
    for (uint i = lane; i < parameters.sampleCount; i += DUCT_PROBE_THREADS) {
        const uint face = workData[base + i].y;
        // A paired sheet alone is not solid evidence. Together with an unambiguous
        // outward backface in the reverse direction it can bound a solid interval.
        const bool backed = face == ProbeBack ||
            (face == ProbePaired && workData[base + (i ^ 1u)].y == ProbeBack);
        back += backed;
        const uint4 choices = uint4(face == ProbeFront || face == ProbePaired ? i : NoIndex,
                                    face == ProbeBack ? i : NoIndex,
                                    !backed ? i : NoIndex, slot);
        indices.xyz = uint3(ChooseSample(indices,choices,0,false),
                            ChooseSample(indices,choices,1,false),
                            ChooseSample(indices,choices,2,true));
    }
    reduction[lane] = indices;
    values[lane].x = back;
    GroupMemoryBarrierWithGroupSync();
    for (uint width = DUCT_PROBE_THREADS / 2; width != 0; width /= 2) {
        if (lane < width) {
            const uint4 a = reduction[lane], b = reduction[lane + width];
            reduction[lane].xyz = uint3(ChooseSample(a,b,0,false), ChooseSample(a,b,1,false),
                                        ChooseSample(a,b,2,true));
            values[lane].x += values[lane + width].x;
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane != 0) return;
    const uint3 picked = reduction[0].xyz;
    const float3 d = float3(picked.x == NoIndex ? Far : asfloat(workData[base + picked.x].x),
                            picked.y == NoIndex ? Far : asfloat(workData[base + picked.y].x),
                            picked.z == NoIndex ? 0 : asfloat(workData[base + picked.z].x));
    const float fraction = values[0].x / parameters.sampleCount;
    const uint stats = parameters.statsBase + 5 * slot;
    workData[stats] = asuint(float4(fraction,d));
    workData[stats + 1] = uint4(picked, parameters.sampleCount);
    for (uint j = 0; j < 3; ++j)
        workData[stats + 2 + j] =
            uint4(asuint(picked[j] == NoIndex ? 0.0 : SphericalDirection(p.key,picked[j],true)),0);
    if (revalidate) {
        const uint slotWord = parameters.slotBase + 3 * slot;
        const bool insideSolid = workData[slotWord + 2].w != 0;
        workData[slotWord + 1].w = asuint(!insideSolid && fraction < .5625 ? 1.0 : 0.0);
    }
}

void SumBlock(float4 value, uint lane) {
    values[lane] = value;
    GroupMemoryBarrierWithGroupSync();
    for (uint width = DUCT_PROBE_THREADS / 2; width != 0; width /= 2) {
        if (lane < width) values[lane] += values[lane+width];
        GroupMemoryBarrierWithGroupSync();
    }
}

float3 MomentTapSum(Probe p, uint hits, uint samples, uint lane, int2 texel) {
    const int2 lo = max(texel-2,0), hi = min(texel,13);
    const uint row = hi.x-lo.x+1;
    const uint taps = row*(hi.y-lo.y+1)*samples;
    float3 sum = 0;
    for (uint i = lane; i < taps; i += DUCT_PROBE_THREADS) {
        const uint sourceCell = i/samples;
        const uint2 cell = uint2(lo) + uint2(sourceCell%row, sourceCell/row);
        const uint index = (cell.x+14*cell.y)*samples + i%samples;
        const float2 q = 14*GeometryUv(p,index,samples)+.5;
        const float2 tent = max(1-abs(q-texel),0);
        const uint4 hit = workData[hits+index];
        const float d = asfloat(hit.x);
        sum += (tent.x*tent.y*asfloat(hit.z)) * float3(d,d*d,1);
    }
    return sum;
}

// Preserve saturated physical endpoints before the project's truncating half conversion.
float WeightedMean(float sum, float weight) {
    return asuint(sum) == asuint(weight) && weight > 0 ? 1 : sum / weight;
}

void GeometryReduce(uint slot, uint target, uint lane, Probe p) {
    const uint n = parameters.tier == 0 ? 4u : 16u;
    const uint count = Moments * n;
    const uint hits = parameters.hitBase + parameters.sampleStride * slot;
    const uint outWord = parameters.geometryBase + (Moments+Directions)*slot + target;
    if (target < Moments) {
        const int2 texel = int2(target % 14, target / 14) + 1;
        float3 sum = MomentTapSum(p,hits,n,lane,texel);
        const bool edgeX = texel.x == 1 || texel.x == 14;
        const bool edgeY = texel.y == 1 || texel.y == 14;
        if (edgeX)
            sum += MomentTapSum(p,hits,n,lane,int2(texel.x == 1 ? 0 : 15,15-texel.y));
        if (edgeY)
            sum += MomentTapSum(p,hits,n,lane,int2(15-texel.x,texel.y == 1 ? 0 : 15));
        if (edgeX && edgeY)
            sum += MomentTapSum(p,hits,n,lane,int2(texel.x == 1 ? 15 : 0,texel.y == 1 ? 15 : 0));
        SumBlock(float4(sum,0),lane);
        if (lane == 0) {
            const float3 merged = values[0].xyz;
            workData[outWord] = asuint(float4(WeightedMean(merged.x,merged.z), WeightedMean(merged.y,merged.z),0,0));
        }
    } else {
        const uint cell = target-Moments;
        const float3 normal = OctDirection(cell,6);
        float3 numerator = 0, denominator = 0;
        const float3 alpha2 = float3(1.0/81,16.0/81,1);
        for (uint i = lane; i < count; i += DUCT_PROBE_THREADS) {
            const float3 d = normalize(OctVector(GeometryUv(p,i,n)));
            const float cosTheta = dot(normal,d);
            if (cosTheta <= 0) continue;
            const uint4 record = workData[hits+i];
            const float ndh2 = .5 * (1 + cosTheta);
            const float3 g = ndh2*(alpha2-1)+1;
            const float3 w = cosTheta*asfloat(record.z)*alpha2/(g*g);
            denominator += w;
            if (record.y == 0) numerator += w;
        }
        SumBlock(float4(numerator,0),lane);
        const float3 sky = values[0].xyz;
        GroupMemoryBarrierWithGroupSync();
        SumBlock(float4(denominator,0),lane);
        if (lane == 0) {
            float mirror = 0, footprint = 0;
            for (uint j = 0; j < 4; ++j) {
                const uint4 hit = workData[hits+count+4*cell+j];
                const float weight = asfloat(hit.z);
                footprint += weight;
                if (hit.y == 0) mirror += weight;
            }
            const float3 sum = values[0].xyz;
            workData[outWord] = asuint(float4(WeightedMean(mirror,footprint),
                WeightedMean(sky.x,sum.x), WeightedMean(sky.y,sum.y), WeightedMean(sky.z,sum.z)));
        }
    }
}

void EnergyReduce(uint slot, uint target, uint lane, Probe p) {
    const float3 normal = OctDirection(target,6);
    const uint dest = parameters.energyBase + 3*(Directions*slot + target);
    float4 total = parameters.sampleFirst == 0 ? 0 : asfloat(workData[dest]);
    float4 mean = parameters.sampleFirst == 0 ? 0 : asfloat(workData[dest+1]);
    float3 m2 = parameters.sampleFirst == 0 ? 0 : asfloat(workData[dest+2].xyz);
    for (uint block = 0; block < parameters.sampleCount; block += 32) {
        float4 weighted = 0;
        if (lane < 32) {
            const uint i = block + lane;
            const float3 d = SphericalDirection(p.key,parameters.sampleFirst+i,false);
            const float c = max(dot(normal,d),0);
            weighted = c*float4(asfloat(workData[parameters.pathBase+slot*128+i].xyz),1);
        }
        SumBlock(weighted,lane);
        if (lane == 0) {
            const float4 blockSum = values[0];
            total += blockSum;
            const float3 estimate = Pi*blockSum.xyz / blockSum.w;
            const float3 delta = estimate - mean.xyz;
            mean = float4(mean.xyz + delta/(mean.w+1), mean.w+1);
            m2 += delta * (estimate - mean.xyz);
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane == 0) {
        const float3 error = sqrt(max(m2,0) / max(1,mean.w*(mean.w-1)));
        const float a = parameters.tier == 0 ? .002 : .0005, r = parameters.tier == 0 ? .15 : .05;
        const bool highVariance = any(2*error > a + r*abs(mean.xyz));
        workData[dest] = asuint(total);
        workData[dest+1] = asuint(mean);
        workData[dest+2] = uint4(asuint(m2), highVariance);
    }
}

uint HalfBits(float value) {
    const uint bits = asuint(value), sign = (bits >> 16) & 0x8000;
    const int exponent = int((bits >> 23) & 255) - 127 + 15;
    uint mantissa = bits & 0x7fffff;
    if (exponent <= 0) {
        if (exponent < -10) return sign;
        mantissa = (mantissa | 0x800000) >> (1 - exponent);
        return sign | (mantissa >> 13);
    }
    if (exponent >= 31) return sign | 0x7c00 | (mantissa != 0 ? 0x0200 : 0);
    return sign | (uint(exponent) << 10) | (mantissa >> 13);
}

uint PackPair(float2 v) { return HalfBits(v.x) | (HalfBits(v.y) << 16); }

uint PackedWord(uint slot, uint word, Probe p) {
    if (word >= 512) return word == 512 ? PackPair(p.offsetValid.xy)
                            : (word == 513 ? PackPair(p.offsetValid.zw) : 0);
    const bool valid = p.offsetValid.w == 1;
    const uint output = parameters.geometryBase + slot * (Moments+Directions);
    if (word < 128) {
        const uint pixel = word/2;
        const uint2 coord = FoldOct(uint2(pixel%8, pixel/8),6)-1;
        float3 e = 0;
        if (valid && p.interior) {
            const float4 a = asfloat(workData[parameters.energyBase+3*(slot*Directions+coord.x+6*coord.y)]);
            e = Pi*a.xyz/a.w;
            if (!all(isfinite(e)) || any(e < 0) || any(e > 65504))
                InterlockedMin(workData[parameters.faultBase+slot].x, word);
        }
        return word & 1 ? PackPair(float2(e.z, 1)) : PackPair(e.xy);
    }
    if (!valid) return 0;
    const uint pixel = word - 128;
    const uint2 coord = uint2(pixel%16,pixel/16);
    float2 pair;
    if (coord.y < 16) {
        const uint2 fold = FoldOct(coord,14)-1;
        pair = asfloat(workData[output+fold.x+14*fold.y].xy);
    } else {
        const uint2 fold = FoldOct(uint2(coord.x%8,coord.y-16),6)-1;
        const float4 sky = asfloat(workData[output+Moments+fold.x+6*fold.y]);
        pair = coord.x < 8 ? sky.xy : sky.zw;
    }
    if (!all(isfinite(pair)) || any(pair < 0) || any(pair > 1.000001))
        InterlockedMin(workData[parameters.faultBase+slot].x, word);
    return PackPair(saturate(pair));
}

void EnergyStatus(uint slot, Probe p) {
    const uint dest = parameters.energyBase + 3*Directions*slot;
    const uint geom = parameters.geometryBase + (Moments+Directions)*slot;
    bool uncertain = false, open = false, lit = false;
    if (p.offsetValid.w == 1 && p.interior) {
        for (uint i = 0; i < Directions; ++i) {
            uncertain = uncertain || workData[dest+3*i+2].w != 0;
            lit = lit || any(asfloat(workData[dest+3*i].xyz) > 0);
            open = open || any(asfloat(workData[geom+Moments+i]) > 0);
        }
        if (!open && !lit) {
            float meanDistance = 0;
            for (uint i = 0; i < Moments; ++i)
                meanDistance += asfloat(workData[geom+i].x);
            open = meanDistance > .05 * Moments;
        }
    }
    workData[parameters.statsBase+slot] = uint4(uncertain, open && !lit, 0, 0);
}

[numthreads(DUCT_PROBE_THREADS,1,1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    const uint slot = group.x;
    if (slot >= parameters.activeSlots || ((parameters.flags >> slot) & 1u) != 0) return;
    const Probe p = LoadProbe(slot);
    const uint job = group.y*DUCT_PROBE_THREADS+lane;
    const uint op = parameters.op;
    if (op == DUCT_PROBE_RELOCATE_TRACE || op == DUCT_PROBE_GEOMETRY_TRACE) {
        const bool geometry = op == DUCT_PROBE_GEOMETRY_TRACE;
        if (job < parameters.sampleCount && (!geometry || p.offsetValid.w == 1))
            TraceProbe(slot,parameters.sampleFirst+job,p,geometry);
    } else if (op == DUCT_PROBE_RELOCATE_REDUCE || op == DUCT_PROBE_REVALIDATE) {
        RelocationStats(slot,lane,p,op == DUCT_PROBE_REVALIDATE);
    } else if (op == DUCT_PROBE_GEOMETRY_REDUCE && p.offsetValid.w == 1) {
        GeometryReduce(slot,group.y,lane,p);
    } else if (op == DUCT_PROBE_ENERGY_TRACE && p.offsetValid.w == 1 && p.interior) {
        if (job < parameters.sampleCount) {
            const uint i = parameters.sampleFirst+job;
            const Ray ray = SpawnAtProbe(p.anchor,SphericalDirection(p.key,i,false));
            const float3 L = TraceTransport(ray,Mix(p.key ^ Mix(i)),DUCT_RAY_BAKE_PROBE,1.0);
            workData[parameters.pathBase+slot*128+job] = asuint(float4(L,0));
        }
    } else if (op == DUCT_PROBE_ENERGY_REDUCE && p.offsetValid.w == 1 && p.interior) {
        EnergyReduce(slot,group.y,lane,p);
    } else if (op == DUCT_PROBE_ENERGY_STATUS && lane == 0) {
        EnergyStatus(slot,p);
    } else if (op == DUCT_PROBE_PACK && job < DUCT_PROBE_PACK_WORDS) {
        const uint word = 4*job;
        workData[parameters.packedBase+slot*DUCT_PROBE_PACK_WORDS+job] =
            uint4(PackedWord(slot,word,p), PackedWord(slot,word+1,p), PackedWord(slot,word+2,p),
                  PackedWord(slot,word+3,p));
    }
}
