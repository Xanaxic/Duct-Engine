#include "../../../shaders/src/scene_renderer/shared/scene_indexed_material_coverage.hlsli"

struct Input {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint selector : TEXCOORD8;
};

float4 main(Input input) : SV_Target0 {
    const uint row = input.selector & 0x7fffu;
    const uint bank = input.selector >> 31u;
    const GpuMaterial material = MaterialRecords[row];
    const uint t = material.textures0123[(uint)input.position.x & 1u];
    const uint s = material.texture4Samplers012.y + (((uint)input.position.y & 1u) ^ bank) * 128u;
    const float value = MaterialTextures[NonUniformResourceIndex(t)]
        .SampleLevel(MaterialSamplers[NonUniformResourceIndex(s)], float2(0.375, 0.5), 0).r;
    const float mixed = !WaveActiveAllEqual(t) && !WaveActiveAllEqual(s) ? 1.0 : 0.0;
    return float4(value, material.baseColorFactor.y, (float)bank, mixed);
}
