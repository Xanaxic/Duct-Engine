#include "ocean_draw.hlsli"
#ifdef __spirv__
[[vk::binding(9,0)]]
#endif
ConstantBuffer<OceanDraw> ocean:register(b9,space0);
#ifdef __spirv__
[[vk::binding(10,0),vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement:register(t10,space0);
#ifdef __spirv__
[[vk::binding(10,0),vk::combinedImageSampler]]
#endif
SamplerState displacementSampler:register(s10,space0);
#ifdef __spirv__
[[vk::binding(11,0),vk::combinedImageSampler]]
#endif
Texture2D<float> nearCoverage:register(t11,space0);
#ifdef __spirv__
[[vk::binding(11,0),vk::combinedImageSampler]]
#endif
SamplerState nearCoverageSampler:register(s11,space0);
#ifdef __spirv__
[[vk::binding(12,0),vk::combinedImageSampler]]
#endif
Texture2D<float> interfaceDepth:register(t12,space0);
#ifdef __spirv__
[[vk::binding(12,0),vk::combinedImageSampler]]
#endif
SamplerState interfaceDepthSampler:register(s12,space0);
#define kPi kOceanPi
#include "ocean_common.hlsli"
#undef kPi
static const float kWaterEta=1.333, kF0=.02037;
#include "ocean_scattering_phase.hlsli"
#include "ocean_wave_point.hlsli"
#include "ocean_water_transport.hlsli"
float3 TransparentWaterRadiance(float3 hdr,float4 screen,float3 X) {
    int3 p=int3(screen.xy,0);
    if(screen.z>=interfaceDepth.Load(p)) discard;
    float c=ocean.viewMedium.x>0?1:nearCoverage.Load(p);
    float3 air=hdr;
    if(c<1 && (mediumFlags.x|mediumFlags.y)!=0) air=ApplyTransparentMedium(hdr,screen.xy,X);
    if(c<=0) return air;
    float3 A=MediumUnproject(screen.xy*viewportOriginInvExtent.zw,0);
    float3 L=normalize(lightDirectionIntensity.xyz+float3(0,1e-8,0));
    float3 sky=irradianceCubemap.SampleLevel(irradianceSampler,float3(0,1,0),0).rgb;
    WaterTransport m=IntegrateWaterSegment(A,X,L,lightColorAmbient.rgb*lightDirectionIntensity.w*smoothstep(-.015,.035,L.y),sky,0);
    return lerp(air,m.J+hdr*m.T,c);
}
