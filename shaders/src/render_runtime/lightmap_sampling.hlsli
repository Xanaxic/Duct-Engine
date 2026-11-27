float3 CosineDirectionFromUv(float3 n, float2 uv) {
    float u = uv.x, phi = (2*Pi)*uv.y;
    float3 x = normalize(cross(abs(n.z) < .8 ? float3(0,0,1) : float3(1,0,0), n));
    float sn, cs; sincos(phi,sn,cs);
    return normalize((x*cs + cross(n,x)*sn)*sqrt(u) + n*sqrt(1-u));
}

struct Signal {
    float3 energy, moment;
};
struct Estimate {
    Signal a, b;
};

uint SignalIndex(uint base, uint i) { return base + 4u*i; }
Estimate LoadEstimate(uint base, uint i) {
    const uint x = SignalIndex(base,i);
    Estimate s;
    s.a.energy=asfloat(workData[x].xyz); s.a.moment=asfloat(workData[x+1].xyz);
    s.b.energy=asfloat(workData[x+2].xyz); s.b.moment=asfloat(workData[x+3].xyz);
    return s;
}
void StoreEstimate(uint base, uint i, Estimate s) {
    const uint x = SignalIndex(base,i);
    workData[x]=uint4(asuint(s.a.energy),0); workData[x+1]=uint4(asuint(s.a.moment),0);
    workData[x+2]=uint4(asuint(s.b.energy),0); workData[x+3]=uint4(asuint(s.b.moment),0);
}

uint JoinKey(uint seed, uint value) { return Mix(seed + 0x9e3779b9u + Mix(value)); }
uint SampleKey(uint2 pixel, bool pilot, uint setId) {
    const uint2 coord = workData[1].zw + pixel;
    const uint2 id = workData[0].yz;
    const uint root = JoinKey(JoinKey(JoinKey(id.x,id.y),coord.x),coord.y);
    return JoinKey(JoinKey(root,pilot ? 0xb98a8469u : 0x783bc741u),setId);
}
uint2 SobolBits(uint index) {
    uint gray = index^(index>>1);
    uint dy=0;
    uint direction=0x80000000u;
    [loop] for (uint g=gray; g!=0; g>>=1u) {
        if (g&1u) dy^=direction;
        direction^=direction>>1u;
    }
    return uint2(reversebits(gray),dy);
}
uint2 Scramble(uint key) { return uint2(JoinKey(key,0u),JoinKey(key,1u)); }
float2 SobolUv(uint2 bits, uint2 scramble) {
    return (float2((bits^scramble)>>9)+.5)*(1.0/8388608.0);
}
bool FiniteSignal(float3 value) {
    return all((asuint(value)&0x7f800000u)!=0x7f800000u);
}

static const float LightmapEpsilon = 1.0/16777216.0;
static const uint HitCountMask = 0xffffu;
static const uint BothSetsHit = 3u << 16u;
static const uint BadSignal = 1u << 31u;

uint ChooseProduction(Estimate pilot, uint hits) {
    if ((hits&HitCountMask)<8u || (hits&BothSetsHit)!=BothSetsHit)
        return DUCT_LM_FINAL_MAX_PAIRS;
    const float3 mean = (pilot.a.energy+pilot.b.energy)*.03125;
    const float3 delta = abs(pilot.a.energy-pilot.b.energy)*.0625;
    const float y = Luminance(mean);
    const float e = max(delta.x,max(delta.y,delta.z))/(.06*max(mean.x,max(mean.y,mean.z))+8*LightmapEpsilon);
    const float m = (length(pilot.a.moment-pilot.b.moment)*.0625)/(.10*y+8*LightmapEpsilon);
    const float factor = max(e,m);
    const float n = 32*factor*factor;
    return n <= DUCT_LM_FINAL_MIN_PAIRS ? DUCT_LM_FINAL_MIN_PAIRS :
           n <= DUCT_LM_FINAL_MID_PAIRS ? DUCT_LM_FINAL_MID_PAIRS : DUCT_LM_FINAL_MAX_PAIRS;
}

void TraceBatch(uint2 pixel, uint i) {
    const Item root = ReadItem(i);
    if (!root.valid) return;
    const uint first=parameters.pairStart, end=first+parameters.pairCount;
    const uint pilotCount=workData[0].w;
    const uint total=workData[3].z;
    const uint stateAddress=parameters.items+13u*WorkCount()+i;
    uint4 state=uint4(total,0,0,0);
    if (first!=0) state=workData[stateAddress];
    if (first>=pilotCount+state.x) return;
    precise Estimate sum=(Estimate)0;
    if (first!=0) sum=LoadEstimate(parameters.accum,i);
    // Only the first iteration of each independent sequence constructs its pixel scramble.
    const bool pilotBatch=first<pilotCount;
    const uint keyA=SampleKey(pixel,pilotBatch,0);
    const uint keyB=SampleKey(pixel,pilotBatch,1);
    const uint2 a0=Scramble(JoinKey(keyA,0xf84a78d3u)), a1=Scramble(JoinKey(keyA,0x151d2b19u));
    const uint2 b0=Scramble(JoinKey(keyB,0xf84a78d3u)), b1=Scramble(JoinKey(keyB,0x151d2b19u));
    [loop] for (uint pair=first; pair<end; ++pair) {
        const uint number=pilotBatch ? pair : pair-pilotCount;
        if (!pilotBatch && number>=state.x) break;
        const uint setId=number&1u, index=number>>1u;
        const uint key=setId==0 ? keyA : keyB;
        const uint random=JoinKey(JoinKey(key,0x893dfe6bu),index);
        const uint2 bits=SobolBits(index);
        const float3 w0=CosineDirectionFromUv(root.nref,SobolUv(bits,setId==0 ? a0 : b0));
        const float3 w1=CosineDirectionFromUv(root.nref,SobolUv(bits,setId==0 ? a1 : b1));
        float3 directMoment;
        const float3 c=Direct(root.surface,root.nref,JoinKey(random,2),0,DUCT_RAY_BAKE_LIGHTMAP,directMoment);
        const float3 c0=ContinueAlong(root.surface,w0,JoinKey(random,0),DUCT_RAY_BAKE_LIGHTMAP);
        const float3 c1=ContinueAlong(root.surface,w1,JoinKey(random,1),DUCT_RAY_BAKE_LIGHTMAP);
        const float3 energy=c+.5*(c0+c1);
        const float3 moment=directMoment-Luminance(c)*(2.0/3.0)*root.nref
                            +.5*(Luminance(c0)-Luminance(c1))*(w0-w1);
        if (setId==0) { sum.a.energy+=energy; sum.a.moment+=moment; ++state.y; }
        else { sum.b.energy+=energy; sum.b.moment+=moment; ++state.z; }
        if (any(c0+c1>0)) {
            state.w+=uint((state.w&HitCountMask)<HitCountMask);
            state.w|=1u<<(16u+setId);
        }
    }
    if (pilotBatch && end==pilotCount) {
        const bool finite=FiniteSignal(sum.a.energy) && FiniteSignal(sum.a.moment) &&
                          FiniteSignal(sum.b.energy) && FiniteSignal(sum.b.moment);
        state=uint4(ChooseProduction(sum,state.w),0,0,finite ? 0u : BadSignal);
        sum=(Estimate)0;
    } else if (!pilotBatch && end>=pilotCount+state.x) {
        const float invA=1.0/max(state.y,1u), invB=1.0/max(state.z,1u);
        sum.a.energy*=invA; sum.a.moment*=invA;
        sum.b.energy*=invB; sum.b.moment*=invB;
        // N=1 needs real energy in both lanes for filtering, but never directional confidence.
        if (state.z==0) sum.b=sum.a;
    }
    workData[stateAddress]=state;
    StoreEstimate(parameters.accum,i,sum);
}
