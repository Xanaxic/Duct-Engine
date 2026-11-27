#include "ray_bake_transport.hlsli"

uint2 WorkSize() { return workData[2].xy; }
uint Receiver() { return workData[0].x; }

uint WorkCount() { return WorkSize().x * WorkSize().y; }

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
    item.surface.reverseTwin = s.y >= 2 ? s.y - 2 : DUCT_RAY_BAKE_NO_AUX;
    item.surface.ng = asfloat(g.xyz);
    item.nref = asfloat(n.xyz);
    if (dot(item.nref,item.nref) == 0) item.nref = item.surface.ng;
    item.footprint = asfloat(s.x);
    item.receiver = g.w;
    item.chart = n.w;
    item.valid = s.y != 0 && g.w == Receiver();
    return item;
}

#include "lightmap_sampling.hlsli"
#include "lightmap_denoise.hlsli"

bool ValidDonor(uint i) {
    uint a = parameters.items+4*i;
    return workData[a+3].y != 0 && workData[a+1].w == Receiver();
}
uint Donor(uint2 pixel) {
    uint i = pixel.y*WorkSize().x+pixel.x;
    if (ValidDonor(i)) return i;
    uint best = 0xffffffffu, bestSq = 9, chart = 0xffffffffu;
    bool contested = false;
    [loop] for (int y = -2; y <= 2; ++y) {
        [loop] for (int x = -2; x <= 2; ++x) {
            int2 p = int2(pixel)+int2(x,y);
            if (any(p < 0) || any(p >= int2(WorkSize()))) continue;
            uint j = uint(p.y)*WorkSize().x+uint(p.x);
            uint d2 = uint(x*x+y*y);
            if (d2 > bestSq || !ValidDonor(j)) continue;
            const uint candidateChart=workData[parameters.items+4*j+2].w;
            if (d2 < bestSq) {
                best=j;
                bestSq=d2;
                chart=candidateChart;
                contested=false;
            } else {
                contested |= candidateChart != chart;
                best=min(best,j);
            }
        }
    }
    // A shared gutter has no chart owner. A half-texel sample on either side must
    // not borrow the other chart's color on a distance tie.
    return contested ? 0xffffffffu : best;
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
        uint a = SignalIndex(parameters.ping,j);
        upper = HalfPixel(workData[a]);
        if (((upper.x & 0x7fff7fffu) | (upper.y & 0x7fffu)) != 0)
            lower = HalfPixel(workData[a+1]);
    }
}
void DilateAndPack(uint2 pixel) {
    if (pixel.x & 1u) return;
    uint2 a, b, c, d;
    const uint2 localPixel = workData[2].zw + pixel;
    ReadPacked(localPixel,a,b);
    c = d = 0;
    if (pixel.x + 1u < workData[3].x)
        ReadPacked(localPixel + uint2(1,0),c,d);
    // A single owner per uint4: no component races with neighboring invocations.
    uint word = (pixel.y*parameters.rowPitchUints+2*pixel.x)/4;
    workData[parameters.upper+word] = uint4(a,c);
    workData[parameters.lower+word] = uint4(b,d);
}
[numthreads(DUCT_LM_GROUP_SIZE,DUCT_LM_GROUP_SIZE,1)]
void main(uint3 groupPixel : SV_DispatchThreadID, uint3 groupId : SV_GroupID,
          uint lane : SV_GroupIndex) {
    const uint op = parameters.control & 255u;
    if (op == DUCT_LM_TRACE_BATCH) {
        const uint logical=(groupId.x+DUCT_LM_TRACE_GROUPS_X*groupId.y)*
                           (DUCT_LM_GROUP_SIZE*DUCT_LM_GROUP_SIZE)+lane;
        if (logical>=parameters.tileExtent) return;
        const uint slot=parameters.tileOrigin+logical;
        if (slot>=workData[3].w) return;
        const uint i=workData[DUCT_LM_HEADER_WORDS+slot/4u][slot&3u];
        const uint w=WorkSize().x;
        TraceBatch(uint2(i%w,i/w),i);
        return;
    }
    uint2 extent = uint2(parameters.tileExtent & 65535u,parameters.tileExtent >> 16);
    if (any(groupPixel.xy >= extent)) return;
    uint2 pixel = groupPixel.xy+uint2(parameters.tileOrigin & 65535u,parameters.tileOrigin >> 16);
    if (any(pixel >= (op == DUCT_LM_DILATE_AND_PACK ? workData[3].xy : WorkSize()))) return;
    uint i = pixel.y*WorkSize().x+pixel.x;
    switch (op) {
        case DUCT_LM_BUILD_GUIDE: BuildGuide(pixel,i); break;
        case DUCT_LM_DENOISE_ATROUS: Denoise(pixel,i); break;
        case DUCT_LM_ENCODE_DIRECTION: Encode(i); break;
        case DUCT_LM_DILATE_AND_PACK: DilateAndPack(pixel); break;
    }
}
