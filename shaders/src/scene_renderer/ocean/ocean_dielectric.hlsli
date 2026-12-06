// I points from the water towards the interface. N faces the incident water ray.
struct DielectricExit { float F; float3 T; bool tir; };
DielectricExit WaterToAir(float3 I, float3 N) {
    const float eta=1.333;
    float ci=saturate(-dot(I,N)), s2=eta*eta*(1-ci*ci);
    DielectricExit s; s.tir=s2>=1; s.F=1; s.T=0;
    if(!s.tir) {
        float ct=sqrt(1-s2);
        float rs=(eta*ci-ct)/(eta*ci+ct), rp=(ci-eta*ct)/(ci+eta*ct);
        s.F=.5*(rs*rs+rp*rp);
        s.T=eta*I+(eta*ci-ct)*N;
    }
    return s;
}

// Diffuse transmission through a layer of whitecaps; the incident fields, not a
// surface emission term, light the underside. Attenuate the window only once.
float3 FoamUnderside(float3 background,float fresh,float residue,float age,float strength,
                    float3 albedo,float agedTint,float sunCosine,float3 sun,float3 sky){
    float covered=1-exp(-max(0,strength*(fresh+residue)));
    float3 diffuse=albedo*lerp(1,agedTint,smoothstep(0,3,age))*
                   (.32*sky+.08*sun*saturate(sunCosine))/kPi;
    return lerp(background,diffuse,covered);
}
