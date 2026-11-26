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

#include "ray_bake_common.hlsli"
#include "ray_bake_trace_sw.hlsli"
#include "ray_bake_transport.hlsli"

uint Size() { return parameters.control >> 16; }
uint Receiver() { return parameters.pairsReceiver >> 16; }

uint LaneKey(uint texel, uint pair, uint lane) {
    return Mix(Mix(Mix(Receiver()) ^ texel) ^ ((pair << 2) | lane));
}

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
        float3 c = Direct(root.surface,root.nref,LaneKey(i,pair,2),0,baked,DUCT_RAY_BAKE_LIGHTMAP,directWi);
        float3 c0 = Continuation(root.surface,root.nref,LaneKey(i,pair,0),DUCT_RAY_BAKE_LIGHTMAP,w0);
        float3 c1 = Continuation(root.surface,root.nref,LaneKey(i,pair,1),DUCT_RAY_BAKE_LIGHTMAP,w1);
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
