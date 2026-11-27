#include "forward_lightmap_binding.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/scene/scene_lightmaps.h"

#include <array>

namespace duct::render_pipeline_forward {

auto PrepareLightmapBinding(render_residency::Manager& residency, resource::Registry& resources,
                            resource::Handle<resource::LightmapResource> atlas,
                            render_residency::UploadTransaction* upload)
    -> Result<ForwardLightmapBinding> {
    if (atlas.IsNull()) {
        DUCT_TRY_ASSIGN(const auto fallback, residency.GetLightmapFallback(upload));
        return Result<ForwardLightmapBinding>::Ok(
            {.image = {.texture = fallback.get().atlas}, .rectangles = fallback.get().rectangles});
    }
    DUCT_TRY_ASSIGN(const auto resource, resources.Get(atlas));
    DUCT_TRY_ASSIGN(const auto* record,
                    residency.AdvanceLightmapUpload(atlas, resource.get(), upload));
    if (!record)
        return Result<ForwardLightmapBinding>::Ok({});
    return Result<ForwardLightmapBinding>::Ok({.image = {.texture = record->atlas},
                                               .rectangles = record->rectangles,
                                               .defaultSlot = record->defaultSlot,
                                               .hasBake = true});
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
