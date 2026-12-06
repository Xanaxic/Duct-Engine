#define DUCT_OCEAN_MEDIUM
#include "ocean_surface_lighting.hlsli"
#include "ocean_dielectric.hlsli"
#include "ocean_ssr_geometry.hlsli"
#ifdef __spirv__
[[vk::binding(0,3),vk::combinedImageSampler]]
#endif
Texture2D<float> nearCoverage : register(t0,space3);
#ifdef __spirv__
[[vk::binding(0,3),vk::combinedImageSampler]]
#endif
SamplerState nearCoverageSampler : register(s0,space3);
#ifdef __spirv__
[[vk::binding(1,3),vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceTag : register(t1,space3);
#ifdef __spirv__
[[vk::binding(1,3),vk::combinedImageSampler]]
#endif
SamplerState interfaceTagSampler : register(s1,space3);
#ifdef __spirv__
[[vk::binding(2,3),vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceDepth : register(t2,space3);
#ifdef __spirv__
[[vk::binding(2,3),vk::combinedImageSampler]]
#endif
SamplerState interfaceDepthSampler : register(s2,space3);
#ifdef __spirv__
[[vk::binding(3,3),vk::combinedImageSampler]]
#endif
Texture2D<float> hizPyramid : register(t3,space3);
#ifdef __spirv__
[[vk::binding(3,3),vk::combinedImageSampler]]
#endif
SamplerState hizPyramidSampler : register(s3,space3);
float SolidDepth(int2 p) { return opaqueDepth.Load(int3(clamp(p,0,int2(ocean.ssrExtent.xy)-1),0)); }
bool SolidNormal(int2 p,out float3 n) {
    ReceiverHit r; n=0;
    if(!ReadReceiver((p+.5)/ocean.ssrExtent.xy,r)) return false;
    n=ReceiverNormal(r);return dot(n,n)>.5;
}
float AboveWaterWeight(float3 X,float distance) {
    return smoothstep(0,.08,-LocalWaterDepth(X,.42));
}
#include "ocean_trace_opaque.hlsli"

float3 SkyExit(float3 T,float width) {
    if(ocean.background.w==0) return ocean.background.rgb;
    if(ocean.skyIrradianceHeight.w>0)
        return EvaluatePhysicalSkyDirection(physicalSkyView,physicalSkySampler,T,ocean.skySunAndMediumRange.xyz,
             ocean.skyIrradianceHeight.w,ocean.skyIrradianceHeight.rgb,ocean.transmittedDisk.w,ocean.transmittedDisk.rgb,width.xx);
    return environmentCubemap.SampleLevel(environmentCubemapSampler,T,0).rgb;
}
float3 ExitAirSegment(float3 hdr,float3 start,float3 direction,float distance,float3 sky) {
    // Height and distance are relative to S. The screen-space camera AP/froxel integral
    // follows a different ray and must not be sampled for this leg.
    if(mediumFlags.y!=0 && ocean.skyIrradianceHeight.w>0) {
        AtmosMedium air;air.haze=ocean.viewMedium.y;air.ozone=ocean.viewMedium.z;air.groundAlbedo=0;
        float h=max(0,ocean.skyIrradianceHeight.w+(start.y-cameraPosition.y)*.001);
        float km=distance*.001;
        float3 tr=exp(-km*AtmosDensity(air,AtmosHeightAt(h,direction.y,.5*km)).extinction);
        hdr=tr*hdr+(1-tr)*sky;
    }
    if(mediumFlags.x!=0) {
        float4 f=fogDensityHeightFalloffStart;
        float tau=HeightFogOpticalDepth(f.x,f.y,f.z,f.w,start.y,direction.y,distance);
        float opacity=HeightFogOpacity(tau,fogColorMaxOpacity.w);
        hdr=lerp(hdr,fogColorMaxOpacity.rgb+fogSunRgbStrength.rgb*pow(saturate(dot(direction,lightDirectionIntensity.xyz)),8),opacity);
    }
    return hdr;
}
float3 DeepWater(float3 S,float3 ray,float3 L,float3 sun,float3 sky) {
    return IntegrateWaterSegment(S,S+ray*WaterOpticalRange(),L,sun,sky,0).J;
}
float3 ExitRadiance(float3 S,float3 I,float3 n,float width,float footprint,float3 reflection) {
    DielectricExit exit=WaterToAir(I,n);
    [branch] if(exit.tir) return reflection;
    float3 sky=SkyExit(exit.T,width);
    float4 hit=TraceAboveWaterOpaque(S,exit.T,S+max(.015,footprint)*exit.T,footprint,1);
    float3 air=sky;
    [branch] if(hit.w>0) {
        float3 hdr=opaqueColor.Load(int3(uint2(hit.xy*ocean.ssrExtent.xy),0)).rgb;
        air=lerp(sky,ExitAirSegment(hdr,S,exit.T,hit.z,sky),hit.w);
    }
    return lerp(air,reflection,exit.F);
}
float4 main(float4 pos:SV_Position):SV_Target {
    int2 pixel=int2(pos.xy);float2 uv=pos.xy/ocean.ssrExtent.xy;
    float coverage=ocean.viewMedium.x>0 ? 1 : nearCoverage.Load(int3(pixel,0));
    uint tag=uint(round(255*interfaceTag.Load(int3(pixel,0))));
    float zi=interfaceDepth.Load(int3(pixel,0)), zo=SolidDepth(pixel);
    OceanPath path=ClassifyOceanPath(coverage,tag,zi,zo);
    float3 A=ReceiverWorld(uv,0),I=normalize(ReceiverWorld(uv,.5)-A);
    bool mesh=tag==2 && zi<zo;
    float3 S=ReceiverWorld(uv,mesh?zi:(zo<1?zo:.5));
    bool abyss=zo>=kClearReceiverDepth && !mesh;
    bool horizon=abyss && I.y>1e-6 && A.y<ocean.optics.x;
    if(horizon) S=A+I*((ocean.optics.x-A.y)/I.y);
    float footprint=max(.01,length(ReceiverWorld(uv+1/ocean.ssrExtent.xy,zi)-ReceiverWorld(uv,zi)));
    float2 q=S.xz;
    [branch] if(mesh) q=RestBelow(S.xz,clamp(footprint,.02,4));
    float2 qx=ddx(q),qy=ddy(q);
    float3 normal=float3(0,1,0);
    [branch] if(mesh) {
        float3 tx,tz; DisplacedSurfaceTangents(q,qx,qy,OceanDistance(q),tx,tz);
        normal=GeometricWaterNormal(cross(tz,tx));
    }
    normal=dot(I,normal)>0?-normal:normal;
    float3 nx=ddx(normal),ny=ddy(normal),ix=ddx(I),iy=ddy(I);
#ifdef DUCT_BOUNDARY_HISTORY
    uint kind=path.topology-1;
    if(coverage>=.5 && (mesh||horizon)) kind=WaterToAir(I,normal).tir?4:3;
    return ((kind*16+round(15*coverage))/255).xxxx;
#else
    [branch] if(!path.waterline && path.topology<3) return 0;
    float3 L=normalize(lightDirectionIntensity.xyz+float3(0,1e-8,0));
    float3 sun=lightColorAmbient.rgb*lightDirectionIntensity.w*smoothstep(-.015,.035,L.y);
    float3 sky=irradianceCubemap.SampleLevel(irradianceCubemapSampler,float3(0,1,0),0).rgb;
    if(abyss && !horizon) return float4(DeepWater(A,I,L,sun,sky),coverage);
    float3 farRadiance=0;
    if(mesh || horizon) {
        float ci=-dot(I,normal);
        float width=max(1e-5,length(ix)+length(iy)+length(nx)+length(ny));
        if(abs(ci-sqrt(1-1/(1.333*1.333)))<width) {
            [unroll] for(uint j=0;j<4;++j) {
                float2 o=float2(j&1,j>>1)*.5-.25;
                float3 ray=normalize(I+ix*o.x+iy*o.y), n=normalize(normal+nx*o.x+ny*o.y);
                farRadiance+=.25*ExitRadiance(S,ray,n,width,footprint,DeepWater(S,reflect(ray,n),L,sun,sky));
            }
        } else farRadiance=ExitRadiance(S,I,normal,width,footprint,DeepWater(S,reflect(I,normal),L,sun,sky));
        if(mesh && ocean.whitecap.w>0) {
            float fresh,old,age;SampleFoam(q,qx,qy,fresh,old,age);
            farRadiance=FoamUnderside(farRadiance,fresh,old,age,ocean.foamOptics.x,
                ocean.whitecap.rgb,ocean.foamOptics.y,-dot(normal,L),sun,sky);
        }
    } else farRadiance=EvaluateSubmergedReceiver(S,uv,opaqueColor.Load(int3(pixel,0)).rgb,L);
    WaterTransport view=IntegrateWaterSegment(A,S,L,sun,sky,0);
    return float4(view.J+view.T*farRadiance,coverage);
#endif
}
