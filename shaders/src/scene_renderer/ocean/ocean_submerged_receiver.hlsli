float3 EvaluateSubmergedReceiver(float3 X,float2 uv,float3 hdr,float3 L) {
    if(ocean.interaction.y<=0 || ocean.interaction.z<=0 || L.y<=0 || lightDirectionIntensity.w<=0) return hdr;
    ReceiverHit r;
    if(!ReadReceiver(uv,r)) return hdr;
    WaterReceiver material=UnpackWaterReceiver(opaqueColor.Load(int3(uint2(r.uv*ReceiverExtent()),0)).a);
    if(material.sunVisibility<=0 || !any(material.diffuse>0)) return hdr;
    float3 normal=ReceiverNormal(r);
    if(dot(normal,normal)<.5) return hdr;
    r.p=X;
    float strength=ocean.interaction.y*smoothstep(0,.08,LocalWaterDepth(X,.42));
    if(strength<=0) return hdr;
    float3 response=material.diffuse*lightColorAmbient.rgb*(lightDirectionIntensity.w/kPi);
    float3 air=min(hdr,response*max(dot(normal,L),0)*material.sunVisibility);
    float3 water=ReceiverSunlight(r,normal,L,ocean.absorption.rgb+ocean.water.rgb,material.sunVisibility);
    return max(0,hdr + strength*response*water-saturate(strength)*air);
}
