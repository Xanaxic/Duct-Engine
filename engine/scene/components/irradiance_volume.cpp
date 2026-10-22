#include "irradiance_volume.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

DUCT_ASSET_REF_REFLECT(duct::resource::IrradianceVolumeResource)
DUCT_REFLECT_BEGIN_STABLE(duct::scene::IrradianceVolume, "duct::scene::IrradianceVolume")
DUCT_PROPERTY(spacing, "Spacing")
DUCT_PROPERTY(irradiance, "Irradiance")
DUCT_REFLECT_END()

namespace duct::scene {
auto ComputeIrradianceGrid(const IrradianceVolume& volume, const LocalToWorld& transform)
    -> Result<resource::IrradianceGrid> {
    const auto& m = transform.matrix.m;
    const math::float3 center{m[3][0], m[3][1], m[3][2]};
    const math::float3 edges{math::Length(math::float3{m[0][0], m[0][1], m[0][2]}),
                             math::Length(math::float3{m[1][0], m[1][1], m[1][2]}),
                             math::Length(math::float3{m[2][0], m[2][1], m[2][2]})};
    return resource::MakeIrradianceGrid({center - edges * .5F, center + edges * .5F},
                                        volume.spacing);
}
} // namespace duct::scene
