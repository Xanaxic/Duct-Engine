struct OceanDraw {
    float4 optics;               // sea level, wave scale, roughness, normal strength
    float4 water;                // scattering RGB, view scatter strength
    float4 bubbles;              // bubble RGB, choppiness
    float4 whitecap;             // foam RGB, foam enabled
    float4 lighting;             // environment strength, light scatter, perspective flag, FFT size
    float4 projection;           // pixel height, tan(vertical FOV/2), time, maximum IBL mip
    float4 absorption;           // extinction RGB and scattering reach
    float4 shading;              // sun sharpness, transmission, fade scale, altitude blend
    float4 foamOptics;           // strength, old tint, grain, debug view
    float4 foamGrid[4];          // world XZ origin and width
    float4 skyIrradianceHeight;  // Physical Sky irradiance RGB and observer altitude (km)
    float4 skySunAndMediumRange; // Physical Sky sun direction, horizon medium range in metres
    float4 background;           // Linear clear RGB, skybox drawn
    float4 capillary;            // Unresolved spectral tail covariance, slope strength
    float4 macroAnchor, macroObserver, macroSettings;
    float4 foamTransport; // downwind heading, relative air speed, surface wind, spindrift strength
    float4 interaction;   // refraction, caustics, sun angular radius (rad), published normal
    float4 ssr; // strength, step budget, wave height envelope, maximum ray length (m)
    float4 ssrExtent; // scene and SSR output extents, pixels
    float4 depthProjection; // clip z,w coefficients for view-space Z
    float4x4 view, inverseVp, vp;
    float4 transmittedDisk, viewMedium; // disk transmission and diameter; near medium 0 / -1 / 1
};
