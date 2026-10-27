#pragma once

#include "engine/rendering/render_assets/environment/irradiance_volume_layout.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace duct::resource {
class IrradianceVolumeResource;
}

namespace duct::scene_renderer {
// Transient bake-owned, complete GPU round. The owner must retain the images through all
// submitted view consumers. This is not a resource-registry asset or a partial CPU descriptor.
struct GpuIrradianceVolume {
    render_assets::IrradianceSetLayout layout;
    std::array<rhi::CombinedImageSamplerBinding, 3> images;
    // Visibility established by the producer, not inferred from the ShaderRead layout.
    rhi::ShaderStageMask shaderReadStages = rhi::ShaderStageMask::Fragment;
};
struct IrradianceVolumeSet;
using RenderIrradianceVolume = std::variant<resource::Handle<resource::IrradianceVolumeResource>,
                                            std::shared_ptr<const GpuIrradianceVolume>,
                                            std::shared_ptr<const IrradianceVolumeSet>>;
// Author regions exist even when their derived resource is not ready. Ready black/unsupported
// resources remain present; selection never depends on their energy or validity texels.
struct IrradianceVolumeSet {
    struct Region {
        core::SceneEntityId volumeId{};
        resource::IrradianceGrid grid{};
        std::optional<RenderIrradianceVolume> source;
    };
    std::vector<Region> regions;
};
} // namespace duct::scene_renderer
