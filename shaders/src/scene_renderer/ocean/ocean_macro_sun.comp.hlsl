#include "ocean_common.hlsli"
#include "ocean_macro_occlusion.hlsli"

struct MacroTrace {
    MacroSurface surface;
    float4 sun; // direction toward the world's active directional light
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<MacroTrace> trace : register(b0, space1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("r16f")]]
#endif
RWTexture2D<float> visibility : register(u2);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    float sun = 1.0;
    const float horizontal = length(trace.sun.xz);
    if (trace.surface.settings.y > 0.0 && trace.sun.y > 0.0 && horizontal > 1e-4) {
        const float3 origin = TraceOrigin(id.xy, 1);
        if (TraceActive(origin, trace.surface)) {
            const float gamma = atan(TraceMacroHorizonSlope(origin, trace.sun.xz / horizontal,
                                                           trace.surface, 128.0).x);
            sun = SolarDiskVisibility(atan2(trace.sun.y, horizontal), gamma);
        }
    }
    visibility[id.xy] = sun;
}
