#include "exposure_buffer.inc"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint> exposureData : register(u0, space0);

struct Parameters { uint resetHistory; };
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

[numthreads(256, 1, 1)]
void main(uint i : SV_GroupIndex) {
    exposureData[i] = 0u;
    exposureData[kMoment + i] = 0u;
    exposureData[kLow + i] = 0x7f800000u;
    exposureData[kHigh + i] = 0u;
    if (i == 0u && parameters.resetHistory != 0u) {
        exposureData[kAdaptedEV] = asuint(0.0);
        exposureData[kCurrentExposure] = asuint(1.0);
        exposureData[kValidHistory] = 0u;
    }
}
