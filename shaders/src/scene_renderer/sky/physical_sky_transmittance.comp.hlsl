#include "physical_sky_lut.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputLut : register(u0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= kTauSize)) return;
    const float2 uv = id.xy / float2(kTauSize - 1);
    const float h = AtmosTauHeight(uv.y);
    outputLut[id.xy] = float4(AtmosOpticalDepth(ReadAtmosMedium(), h, AtmosTauMu(h, uv.x)), 0.0);
}
