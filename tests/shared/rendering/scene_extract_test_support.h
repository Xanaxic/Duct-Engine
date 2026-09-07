#pragma once

#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"

namespace duct::tests::rendering {

[[nodiscard]] inline auto EmptyCulling() noexcept -> scene_renderer::ViewCullingResult {
    return {};
}

[[nodiscard]] inline auto ViewFromWorld(ecs::World& world) -> scene_renderer::RenderViewData {
    auto viewResult = world.GetSingleton<scene_renderer::RenderViewData>();
    if (viewResult.IsOk()) {
        return viewResult.Unwrap().get();
    }
    return {};
}

} // namespace duct::tests::rendering
