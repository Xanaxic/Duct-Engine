#pragma once

#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <memory>
#include <variant>

namespace duct::resource {
class IrradianceVolumeResource;
}

namespace duct::scene_renderer {
// Transient bake-owned, complete GPU round. The owner must retain the images through all
// submitted view consumers. This is not a resource-registry asset or a partial CPU descriptor.
struct GpuIrradianceVolume {
    core::SceneEntityId volumeId{};
    resource::IrradianceGrid grid{};
    float maxDistance = 0;
    std::array<rhi::CombinedImageSamplerBinding, 3> images;
    // Visibility established by the producer, not inferred from the ShaderRead layout.
    rhi::ShaderStageMask shaderReadStages = rhi::ShaderStageMask::Fragment;
};
using RenderIrradianceVolume = std::variant<resource::Handle<resource::IrradianceVolumeResource>,
                                            std::shared_ptr<const GpuIrradianceVolume>>;
} // namespace duct::scene_renderer
