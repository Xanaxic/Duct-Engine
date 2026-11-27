#define main ForwardMain
#include "../scene_renderer/forward/variants/scene_shadowed_local_reflections_clustered.frag.hlsl"
#undef main

Texture2DArray FrameAtlas : register(t6, space0);
SamplerState FrameAtlasSampler : register(s6, space0);

float4 main(VertexOutput input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 {
    // Retain the full Forward shader contract in the PSO. The test writes mode zero
    // to read the individual descriptor values without lighting or material math.
    if (environmentFlags.y != 0)
        return ForwardMain(input, isFrontFace);
    if (input.position.y < 4.0)
        return float4(irradianceEnergyAtlas.Load(int3(0, 0, 0)).r,
                      irradianceGeometryAtlas.Load(int3(0, 0, 0)).r,
                      irradianceProbeData.Load(int3(0, 0, 0)).r, lightTable[0] / 255.0);
    const uint page = input.position.x < 4.0 ? 0 : 1;
    return FrameAtlas.SampleLevel(FrameAtlasSampler, float3(0.5, 0.5, page), 0);
}
