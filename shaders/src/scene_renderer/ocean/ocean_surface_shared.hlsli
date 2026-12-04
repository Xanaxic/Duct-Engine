#include "ocean_common.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
    // The medium include owns the 64-byte clustered-light padding too.
#define MEDIUM_F4 float4
#define MEDIUM_U4 uint4
#include "../fog/camera_medium_frame.inc"
#undef MEDIUM_F4
#undef MEDIUM_U4
};


struct OceanDraw {
    float4 optics;       // sea level, wave scale, roughness, normal strength
    float4 water;        // scattering RGB, view scatter strength
    float4 bubbles;      // bubble RGB, choppiness
    float4 whitecap;     // foam RGB, foam enabled
    float4 lighting;     // environment strength, light scatter, perspective flag, FFT size
    float4 projection;   // pixel height, tan(vertical FOV/2), time, maximum IBL mip
    float4 absorption;   // extinction RGB and scattering reach
    float4 shading;      // sun sharpness, transmission, fade scale, altitude blend
    float4 foamOptics;   // strength, old tint, grain, debug view
    float4 foamGrid[4];  // world XZ origin and width
    float4 skyIrradianceHeight; // Physical Sky irradiance RGB and observer altitude (km)
    float4 skySunAndMediumRange; // Physical Sky sun direction, horizon medium range in metres
    float4 background;  // Linear clear RGB, skybox drawn
    float4 capillary;    // Unresolved spectral tail covariance, slope strength
    float4 macroAnchor, macroObserver, macroSettings;
    float4 foamTransport; // downwind heading, relative air speed, surface wind, spindrift strength
};

#ifdef __spirv__
[[vk::binding(5, 1)]]
#endif
ConstantBuffer<OceanDraw> ocean : register(b5, space1);

struct SurfaceVaryings {
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float2 rest : TEXCOORD1;
    nointerpolation uint lod : TEXCOORD2;
};

float OceanDistance(float2 restXZ) {
    return length(float3(restXZ - cameraPosition.xz, ocean.shading.w * (cameraPosition.y - ocean.optics.x)));
}
