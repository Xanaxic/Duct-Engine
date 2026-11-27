static const float GuideKernel[3]={1,2,1};
static const float DenoiseKernel[5]={1,4,6,4,1};

float GeometryWeight(Item a, Item b) {
    if (!b.valid || b.chart!=a.chart || b.receiver!=a.receiver) return 0;
    const float ng=dot(a.surface.ng,b.surface.ng);
    if (ng<0.70710678118) return 0;
    const float3 d=b.surface.p-a.surface.p;
    const float z=max(abs(dot(d,a.surface.ng)),abs(dot(d,b.surface.ng)));
    const float3 pos=max(abs(a.surface.p),abs(b.surface.p));
    const float sz=8*1.1920928955078125e-7*(1+max(pos.x,max(pos.y,pos.z)))+
      .002*min(a.footprint,b.footprint)+.5*length(d)*length(a.surface.ng-b.surface.ng);
    if (z>3*sz) return 0;
    const float ref=saturate(dot(a.nref,b.nref));
    const float ng2=ng*ng, ng4=ng2*ng2, ref2=ref*ref;
    return exp(-.5*(z/sz)*(z/sz))*ng4*ng4*ref2*ref2;
}

float2 Lumas(Estimate v) { return float2(Luminance(v.a.energy),Luminance(v.b.energy)); }
float MeanLuma(float2 y) {
    const uint n=workData[3].z;
    if (workData[0].w!=0 || (n&1u)==0u) return .5*(y.x+y.y);
    return dot(y,float2((n+1u)/2u,n/2u))/n;
}
float Residual(float2 y) {
    const float e=(y.x-y.y)*.5;
    return e*e;
}
float3 MeanChroma(Estimate v, float2 y) {
    return .5*((v.a.energy-y.x)+(v.b.energy-y.y));
}

float3 ChromaVariance(Estimate v, float2 y) {
    const float3 e=.5*((v.a.energy-v.b.energy)-(y.x-y.y));
    return e*e;
}

uint GuideBase() { return parameters.items+12u*WorkCount(); }

void BuildGuide(uint2 pixel, uint i) {
    const Item center=ReadItem(i);
    if (!center.valid) return;
    const Estimate origin=LoadEstimate(parameters.ping,i);
    const float2 y0=Lumas(origin);
    const float centered=MeanLuma(y0);
    const uint4 state=workData[parameters.items+13u*WorkCount()+i];
    // The trace hit bits measure continuation, not direct light. A baked local
    // light can agree in both estimates even when all continuation rays are black.
    const float3 sumEnergy=origin.a.energy+origin.b.energy;
    const float3 difference=abs(origin.a.energy-origin.b.energy);
    const float peak=max(sumEnergy.x,max(sumEnergy.y,sumEnergy.z));
    const float disagreement=max(difference.x,max(difference.y,difference.z))/
                             max(peak,8*LightmapEpsilon);
    const bool bothMeasured=state.y!=0 && state.z!=0 &&
                            min(y0.x,y0.y)>8*LightmapEpsilon;
    const bool directOnly=(state.w&BothSetsHit)==0;
    const float momentNoise=length(origin.a.moment-origin.b.moment)/
                            max(y0.x+y0.y,8*LightmapEpsilon);
    // Two short indirect estimates can agree by chance. Require a production
    // budget and agreement in both signals before protecting an indirect peak.
    const float stable=!bothMeasured ? 0 :
        directOnly ? 1-smoothstep(.025,.10,disagreement) :
        state.y+state.z>=DUCT_LM_FINAL_MIN_PAIRS ?
            1-smoothstep(.002,.008,max(disagreement,momentNoise)) : 0;
    float3 sums=0; // centered mean, centered second moment, luminance residual
    float weight=0;
    [unroll] for (int y=-1; y<=1; ++y) {
        [unroll] for (int x=-1; x<=1; ++x) {
            const int2 q=int2(pixel)+int2(x,y);
            if (any(q<0) || any(q>=int2(WorkSize()))) continue;
            const uint j=uint(q.y)*WorkSize().x+uint(q.x);
            const float w=GuideKernel[y+1]*GuideKernel[x+1]*(i==j ? 1 : GeometryWeight(center,ReadItem(j)));
            if (w==0) continue;
            const Estimate tap=LoadEstimate(parameters.ping,j);
            const float2 l=Lumas(tap);
            const float delta=MeanLuma(l)-centered;
            sums+=w*float3(delta,delta*delta,Residual(l));
            weight+=w;
        }
    }
    const float relative=.15*(centered+LightmapEpsilon);
    const float k=((state.w&BothSetsHit)!=BothSetsHit || Residual(y0)>relative*relative) ? .125 : .0025;
    sums/=weight;
    const float guide=centered+(1-stable)*sums.x;
    const float floorV=lerp(.02,.002,stable)*guide;
    const float variance=max(max(lerp(sums.z,Residual(y0),stable),
                                 (1-stable)*k*max(sums.y-sums.x*sums.x,0)),
                             max(floorV*floorV,LightmapEpsilon*LightmapEpsilon));
    workData[GuideBase()+i]=asuint(float4(guide,variance,stable,0));
}

uint ReadSignalBase() { return (parameters.control&DUCT_LM_READ_PONG)!=0 ? parameters.pong : parameters.ping; }
float Uncertainty(float2 y, float3 guide, float decay) {
    const float floorV=lerp(.02,.002,guide.z)*guide.x;
    return max(max(Residual(y),guide.y*decay),max(floorV*floorV,LightmapEpsilon*LightmapEpsilon));
}

void Denoise(uint2 pixel,uint i) {
    const uint stepSize=(parameters.control>>8)&255u;
    const uint src=ReadSignalBase(), dst=src==parameters.ping ? parameters.pong : parameters.ping;
    const Item center=ReadItem(i);
    if (!center.valid) return;
    const Estimate origin=LoadEstimate(src,i);
    const float3 gy=asfloat(workData[GuideBase()+i].xyz);
    if (gy.z==1) {
        StoreEstimate(dst,i,origin);
        return;
    }
    const float2 sy=Lumas(origin);
    const float y0=stepSize==1 ? gy.x : MeanLuma(sy);
    const float decay=stepSize==1 ? 1 : stepSize==2 ? .25 : .0625;
    const float ui=Uncertainty(sy,gy,decay);
    const float3 chroma=MeanChroma(origin,sy);
    const float3 chromaVariance=ChromaVariance(origin,sy);
    float sumW=36;
    Estimate sum;
    sum.a.energy=36*origin.a.energy; sum.a.moment=36*origin.a.moment;
    sum.b.energy=36*origin.b.energy; sum.b.moment=36*origin.b.moment;
    [loop] for (int dy=-2; dy<=2; ++dy) {
        [loop] for (int dx=-2; dx<=2; ++dx) {
            if (dx==0 && dy==0) continue;
            const int2 q=int2(pixel)+int(stepSize)*int2(dx,dy);
            if (any(q<0) || any(q>=int2(WorkSize()))) continue;
            const uint j=uint(q.y)*WorkSize().x+uint(q.x);
            const float g=GeometryWeight(center,ReadItem(j));
            if (g==0) continue;
            const Estimate tap=LoadEstimate(src,j);
            const float2 tapY=Lumas(tap);
            const float3 tj=asfloat(workData[GuideBase()+j].xyz);
            const float delta=(stepSize==1 ? tj.x : MeanLuma(tapY))-y0;
            const float f=lerp(.02,.002,max(gy.z,tj.z))*(gy.x+tj.x);
            const float d=2.25*(ui+Uncertainty(tapY,tj,decay))+f*f;
            // Equal-luminance colors can still form a sharp edge. Estimate chroma noise
            // from the paired samples, not from spatial variation across the edge.
            const float3 dc=MeanChroma(tap,tapY)-chroma;
            const float3 vc=2.25*(chromaVariance+ChromaVariance(tap,tapY))+
                            f*f+LightmapEpsilon*LightmapEpsilon;
            const float3 wc=vc/(vc+dc*dc);
            const float edge=min(d/(d+delta*delta),min(wc.x,min(wc.y,wc.z)));
            const float w=(1-gy.z)*(DenoiseKernel[dx+2]*DenoiseKernel[dy+2]*g)*edge;
            sumW+=w;
            sum.a.energy+=w*tap.a.energy; sum.a.moment+=w*tap.a.moment;
            sum.b.energy+=w*tap.b.energy; sum.b.moment+=w*tap.b.moment;
        }
    }
    sum.a.energy/=sumW; sum.a.moment/=sumW;
    sum.b.energy/=sumW; sum.b.moment/=sumW;
    StoreEstimate(dst,i,sum);
}

void Encode(uint i) {
    const Item item=ReadItem(i);
    if (!item.valid) return;
    const Estimate s=LoadEstimate(ReadSignalBase(),i);
    const uint4 state=workData[parameters.items+13u*WorkCount()+i];
    const float2 weights=state.z>0 ? float2(state.yz)/float(state.y+state.z) : float2(1,0);
    const float3 energy=s.a.energy*weights.x+s.b.energy*weights.y;
    const float3 moment=s.a.moment*weights.x+s.b.moment*weights.y;
    const float y=Luminance(energy);
    const float3 t=moment+(2.0/3.0)*y*item.nref;
    const float len=length(t), a=max(3*len-2*y,0);
    float3 direction=0;
    if (state.z!=0 && y>0 && len>0 && a>0) {
        const float2 l=Lumas(s);
        const float dy=.5*(l.x-l.y);
        const float3 axis=t/len;
        const float3 dt=.5*(s.a.moment-s.b.moment)+(2.0/3.0)*dy*item.nref;
        const float axial=dot(axis,dt);
        // Propagate the paired residual through a=3*|t|-2*y. A correlated
        // brightness change is not directional noise; perpendicular error
        // instead measures the uncertainty of the axis itself.
        const float sigmaAmplitude=abs(3*axial-2*dy);
        const float sigmaAxis=length(dt-axial*axis);
        const float ce=smoothstep(1,4,y/(abs(dy)+4*LightmapEpsilon));
        const float ca=smoothstep(1,3,a/(sigmaAmplitude+4*LightmapEpsilon));
        const float cd=smoothstep(1,3,len/(sigmaAxis+4*LightmapEpsilon));
        direction=(ce*ca*cd*saturate(a/y))*axis;
    }
    const uint addr=SignalIndex(parameters.ping,i);
    workData[addr]=asuint(float4(energy,1));
    if ((state.w&BadSignal)!=0) workData[addr].x=0x7fc00000u;
    workData[addr+1]=asuint(float4(direction,0));
}
