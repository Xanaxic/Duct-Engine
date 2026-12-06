#include "../scene_renderer/ocean/ocean_common.hlsli"
#include "../scene_renderer/ocean/ocean_draw.hlsli"
#include "../scene_renderer/ocean/ocean_dielectric.hlsli"
#ifdef __spirv__
[[vk::binding(0,0)]]
#endif
ConstantBuffer<OceanDraw> ocean : register(b0);
static const float kWaterEta=1.333,kF0=.02037;
#include "../scene_renderer/ocean/ocean_scattering_phase.hlsli"
// Controlled test field: analytic plane at sea level, no geometry/sky texture filtering.
float3 WavePoint(float2 q,float footprint) { return float3(q.x,0,q.y); }
#include "../scene_renderer/ocean/ocean_water_transport.hlsli"
#ifdef __spirv__
[[vk::binding(1,0),vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> measurements:register(u1);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
    if(id.x>=901 || id.y>=5) return;
    float theta=radians(.1*float(id.x));
    // Rotate the instrument's azimuth: the angular threshold must be isotropic.
    float az=id.y*.76;
    float3 I=float3(cos(az)*sin(theta),cos(theta),sin(az)*sin(theta));
    DielectricExit x=WaterToAir(I,float3(0,-1,0));
    if(id.y<2) {
        float3 sky=x.tir?0:(x.T*.5+.5)*(1-x.F);
        measurements[id.xy]=float4(x.F,sky);
    } else if(id.y==2) {
        float lengthMetres=.1*id.x;
        float3 A=float3(0,-3,0),B=A+float3(lengthMetres,0,0),L=float3(0,1,0);
        WaterTransport m=IntegrateWaterSegment(A,B,L,0,1,0);
        WaterTransport a=IntegrateWaterSegment(A,lerp(A,B,.37),L,0,1,0);
        WaterTransport b=IntegrateWaterSegment(lerp(A,B,.37),B,L,0,1,0);
        float3 e=abs(m.J-(a.J+a.T*b.J)); measurements[id.xy]=float4(m.T,max(e.r,max(e.g,e.b)));
    } else if(id.y==3) {
        float y=clamp(float(id.x)-20,-20,20)*.0005;
        float3 A=float3(0,min(y,0),0),B=float3(0,0,0);
        WaterTransport m=IntegrateWaterSegment(A,B,float3(0,1,0),0,0,0);
        measurements[id.xy]=float4(m.J+m.T*lerp(1.0.xxx,1.0.xxx,x.F),1);
    } else {
        float load=id.x==0?0:20;
        float3 sky=id.x>=2?1:0, sun=id.x>=4?1:0;
        float3 outLight=FoamUnderside(1,load,0,id.x==3?4:0,1,1,.7,1,sun,sky);
        measurements[id.xy]=float4(outLight,1);
    }
}
