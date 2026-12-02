#include "forward_lightmap_binding.h"

#include "engine/core/math/vec4.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/scene/scene_lightmaps.h"

#include <array>

namespace duct::render_pipeline_forward {

auto FindResidentLightmapBinding(const render_residency::Manager& residency,
                                 resource::Handle<resource::LightmapResource> atlas)
    -> ForwardLightmapBinding {
    const auto* record = residency.GetLightmap(atlas);
    if (!record || record->state != render_residency::State::Resident)
        return {};
    return BindCompleteLightmap(*record);
}

auto BindCompleteLightmap(const render_residency::LightmapAtlasRecord& record)
    -> ForwardLightmapBinding {
    return {.image = {.texture = record.atlas},
            .rectangles = record.rectangles,
            .defaultSlot = record.defaultSlot,
            .hasBake = true};
}

auto LightmapRectLayout() -> rhi::VertexBufferLayoutDesc {
    static constexpr std::array attrs{
        rhi::VertexAttributeDesc{.location = 6, .format = rhi::VertexFormat::Float32x4}};
    return {.binding = 1,
            .stride = sizeof(math::float4),
            .attributes = attrs,
            .stepMode = rhi::VertexStepMode::PerInstance};
}

auto BindLightmapRect(rhi::CommandList& commands, const ForwardLightmapBinding& binding,
                      const scene::LightmapSurface* surface) -> Result<void> {
    const auto slot = surface ? surface->surfaceSlot : binding.defaultSlot;
    return commands.SetVertexBufferAt(1, binding.rectangles,
                                      std::uint64_t{slot} * sizeof(math::float4));
}

} // namespace duct::render_pipeline_forward
