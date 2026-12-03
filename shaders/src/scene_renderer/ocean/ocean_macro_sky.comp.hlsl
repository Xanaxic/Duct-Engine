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

// XY lanes share spatially coherent ray work; the Z lanes integrate azimuths
// independently. Both quality modes fit in one 256-thread group.
groupshared float skySamples[8][32];

[numthreads(8, 4, 8)]
void main(uint3 id : SV_DispatchThreadID, uint3 lane : SV_GroupThreadID) {
    const uint directions = uint(trace.surface.settings.z);
    const uint sampleIndex = lane.y * 8 + lane.x;
    float sky = float(directions / 8);
    if (trace.surface.settings.y > 0.0) {
        const float3 origin = TraceOrigin(id.xy, 2);
        if (TraceActive(origin, trace.surface)) {
            sky = 0.0;
            for (uint i = lane.z; i < directions; i += 8) {
                const float angle = (float(i) + 0.5) * kTau / directions;
                float sine, cosine;
                sincos(angle, sine, cosine);
                const float slope = TraceMacroHorizonSlope(origin, float2(cosine, sine),
                                                          trace.surface, 96.0).x;
                // cos²(atan(slope)).
                sky += rcp(1.0 + slope * slope);
            }
        }
    }
    skySamples[lane.z][sampleIndex] = sky;
    GroupMemoryBarrierWithGroupSync();
    if (lane.z == 0) {
        float total = 0.0;
        [unroll] for (uint i = 0; i < 8; ++i)
            total += skySamples[i][sampleIndex];
        visibility[id.xy] = total / directions;
    }
}
