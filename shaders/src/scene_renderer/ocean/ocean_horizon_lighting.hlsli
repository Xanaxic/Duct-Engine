#include "ocean_surface_shared.hlsli"
#include "ocean_atmosphere.hlsli"
#include "ocean_horizon_varyings.hlsli"

struct HorizonSample {
    float4 color : SV_Target0;
    float depth : SV_DepthGreaterEqual;
};

HorizonSample main(HorizonVaryings input) {
    if (ocean.foamOptics.w >= 16) {
        // The analytic horizon is not a triangle on the first-interface buffer.
        HorizonSample empty; empty.color=0; empty.depth=1; return empty;
    }
    const float2 uv = input.uv;
    const MediumRay ray = MediumPixelRay(uv);
    const float pixelAngle = max(fwidth(ray.direction.y), 1e-6);
    const float height = ocean.optics.x - ray.origin.y;
    HorizonSample output;
    // Rays that miss the sea fail the existing Less test against the clear
    // depth. This keeps the shader portable without helper demotion.
    if (height >= 0.0 || ray.direction.y >= 0.0) {
        output.color = 0.0;
        output.depth = 1.0;
    } else {
        output.color = float4(OceanHorizonColor(uv, ray, pixelAngle), 1.0);
        output.depth = kOceanHorizonDepth;
    }
    return output;
}
