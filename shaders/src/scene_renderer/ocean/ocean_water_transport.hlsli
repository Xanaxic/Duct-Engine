// World-space transport in air-calibrated reduced radiance. The interface determines the
// segment endpoints; sampled heights modulate lighting only, never the starting medium.
float2 RestBelow(float2 xz, float footprint) {
    float2 q=xz;
    [unroll] for (uint i=0;i<2;++i) q+=xz-WavePoint(q,footprint).xz;
    return q;
}
float LocalWaterDepth(float3 X,float footprint,float horizontalTolerance) {
    // Invert horizontal choppiness on the filtered FFT surface, in world metres.
    float2 q=X.xz;
    float3 w=WavePoint(q,footprint);
    [loop] for(uint i=0;i<2;++i) {
        float2 error=X.xz-w.xz;
        if(dot(error,error)<=horizontalTolerance*horizontalTolerance) break;
        q+=error; w=WavePoint(q,footprint);
    }
    return w.y-X.y;
}
// Visibility and receiver classification require a tighter inverse than a volume sample.
float LocalWaterDepth(float3 X,float footprint) {
    return LocalWaterDepth(X,footprint,min(.25,.125*footprint));
}

struct WaterTransport { float3 J,T; float lightPath; };
float WaterOpticalRange() {
    float3 sigma=ocean.absorption.rgb+ocean.water.rgb;
    return 16.0/max(min(sigma.r,min(sigma.g,sigma.b)),1e-6);
}
WaterTransport IntegrateWaterSegment(float3 A,float3 B,float3 L,float3 sun,float3 sky,float bubbleCoverage) {
    WaterTransport m; m.J=0; m.T=1; m.lightPath=0;
    float3 AB=B-A; float len=length(AB);
    if(len<=0) return m;
    if(!any(ocean.water.rgb>0) && bubbleCoverage<=0) { m.T=exp(-ocean.absorption.rgb*len); return m; }
    float3 D=AB/len;
    float3 sigmaS=ocean.water.rgb, sigma=sigmaS+ocean.absorption.rgb;
    // Truncate quadrature when even the least attenuated channel is below exp(-16).
    // Transmission itself is evaluated for the entire segment, including its tail.
    float reach=min(len,WaterOpticalRange());
    float3 toLight=-refract(-L,float3(0,1,0),1/kWaterEta);
    float phase=HenyeyGreenstein(dot(D,toLight),.5);
    float previous=0;
    [loop] for(uint i=1;i<=6;++i) {
        float u=i/6.0, end=reach*u*u, ds=end-previous;
        float3 X=A+D*(.5*(previous+end));
        // The volume quadrature represents a finite footprint, not a silhouette.
        // Stop refining once the horizontal residual fits inside its filter radius.
        float footprint=max(.25,.125*ds);
        float depth=max(LocalWaterDepth(X,footprint,.5*footprint),0);
        float lightPath=depth/max(toLight.y,.15);
        if(i==2) m.lightPath=lightPath;
        float bubble=.52*bubbleCoverage*exp(-depth/.55);
        float3 ext=sigma+bubble,tau=ds*ext,tr=exp(-tau);
        float3 integral=float3(tau.r<.001?ds*(1-.5*tau.r):(1-tr.r)/max(ext.r,1e-20),
                               tau.g<.001?ds*(1-.5*tau.g):(1-tr.g)/max(ext.g,1e-20),
                               tau.b<.001?ds*(1-.5*tau.b):(1-tr.b)/max(ext.b,1e-20));
        float3 bubbles=.99*bubble*ocean.bubbles.rgb;
        float3 diffuse=(sigmaS+bubbles)*sky*exp(-sigma*depth)*(.5*ocean.water.w);
        float3 direct=(sigmaS*phase+bubbles/(4*kPi))*sun*(1-FresnelWater(saturate(L.y)))
                     *exp(-sigma*lightPath)*ocean.lighting.y*ocean.shading.y;
        m.J+=m.T*integral*(diffuse+direct); m.T*=tr; previous=end;
    }
    m.T*=exp(-sigma*(len-reach)); return m;
}
