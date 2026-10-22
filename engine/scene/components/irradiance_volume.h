#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::scene {
struct IrradianceVolume {
    float spacing = resource::kIrradianceSpacingDefault;
    resource::Ref<resource::IrradianceVolumeResource> irradiance;
    DUCT_REFLECT()
};

// World-axis box from LocalToWorld translation and column lengths, as for reflection probes.
[[nodiscard]] auto ComputeIrradianceGrid(const IrradianceVolume& volume,
                                         const LocalToWorld& transform)
    -> Result<resource::IrradianceGrid>;
} // namespace duct::scene
