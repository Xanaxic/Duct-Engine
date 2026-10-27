#include "irradiance_volume.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

DUCT_ASSET_REF_REFLECT(duct::resource::IrradianceVolumeResource)
DUCT_REFLECT_BEGIN_STABLE(duct::scene::IrradianceVolume, "duct::scene::IrradianceVolume")
DUCT_PROPERTY(spacing, "Spacing")
DUCT_PROPERTY(irradiance, "Irradiance")
DUCT_VERSION(2)
DUCT_PROPERTY(spacingScale, "Spacing scale")
DUCT_REFLECT_END()

namespace duct::scene {
auto ComputeIrradianceGrid(const IrradianceVolume& volume, const LocalToWorld& transform)
    -> Result<resource::IrradianceGrid> {
    const auto& m = transform.matrix.m;
    const math::float3 center{m[3][0], m[3][1], m[3][2]};
    const math::float3 edges{math::Length(math::float3{m[0][0], m[0][1], m[0][2]}),
                             math::Length(math::float3{m[1][0], m[1][1], m[1][2]}),
                             math::Length(math::float3{m[2][0], m[2][1], m[2][2]})};
    // Keep the existing scalar author's range contract before applying an explicit axis ratio.
    if (!std::isfinite(volume.spacing) || volume.spacing < resource::kIrradianceSpacingMin ||
        volume.spacing > resource::kIrradianceSpacingMax)
        return Result<resource::IrradianceGrid>::Err(ErrorCode::InvalidData,
                                                     "Irradiance spacing must be in [0.25, 8] m",
                                                     ErrorSubsystem::Resource);
    return resource::MakeIrradianceGrid({center - edges * .5F, center + edges * .5F},
                                        math::float3{volume.spacing * volume.spacingScale.x,
                                                     volume.spacing * volume.spacingScale.y,
                                                     volume.spacing * volume.spacingScale.z});
}
} // namespace duct::scene
