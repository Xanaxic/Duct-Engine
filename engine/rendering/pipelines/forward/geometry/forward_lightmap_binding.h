#pragma once

#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/resource/resource_handle.h"

namespace duct::resource {
class Registry;
class LightmapResource;
} // namespace duct::resource
namespace duct::render_residency {
class Manager;
struct LightmapAtlasRecord;
} // namespace duct::render_residency
namespace duct::scene {
struct LightmapSurface;
}
namespace duct::rhi {
class CommandList;
}

namespace duct::render_pipeline_forward {

struct ForwardLightmapBinding {
    rhi::CombinedImageSamplerBinding image;
    rhi::BufferHandle rectangles;
    std::uint32_t defaultSlot = 0;
    bool hasBake = false;
};

[[nodiscard]] auto BindCompleteLightmap(const render_residency::LightmapAtlasRecord& record)
    -> ForwardLightmapBinding;
[[nodiscard]] auto FindResidentLightmapBinding(const render_residency::Manager& residency,
                                               resource::Handle<resource::LightmapResource> atlas)
    -> ForwardLightmapBinding;
[[nodiscard]] auto LightmapRectLayout() -> rhi::VertexBufferLayoutDesc;
[[nodiscard]] auto BindLightmapRect(rhi::CommandList& commands,
                                    const ForwardLightmapBinding& binding,
                                    const scene::LightmapSurface* surface) -> Result<void>;

} // namespace duct::render_pipeline_forward
