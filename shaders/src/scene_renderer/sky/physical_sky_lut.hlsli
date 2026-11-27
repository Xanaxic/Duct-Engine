#include "../../../../engine/rendering/scene_renderer/physical_atmosphere_shared.h"

struct AtmosParameters {
    float4 mediumHeight;
    float4 groundSun;
};
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<AtmosParameters> parameters;
#else
ConstantBuffer<AtmosParameters> parameters : register(b0, space1);
#endif

static const uint2 kTauSize = uint2(256, 64);
static const uint2 kMultiSize = uint2(32, 32);

AtmosMedium ReadAtmosMedium() {
    AtmosMedium medium;
    medium.haze = parameters.mediumHeight.x;
    medium.ozone = parameters.mediumHeight.y;
    medium.groundAlbedo = parameters.groundSun.xyz;
    return medium;
}
