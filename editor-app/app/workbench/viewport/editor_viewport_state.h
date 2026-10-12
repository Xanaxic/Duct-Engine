#pragma once

#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace duct::editor {

inline constexpr std::size_t kViewportSlotCount = 4;

enum class ViewportRenderMode : std::uint8_t { Lit, Wireframe };

[[nodiscard]] constexpr auto IsValidViewportRenderMode(ViewportRenderMode mode) noexcept -> bool {
    return mode == ViewportRenderMode::Lit || mode == ViewportRenderMode::Wireframe;
}

struct ViewportWorkspaceState {
    scene_viewport::LayoutMode layoutMode = scene_viewport::LayoutMode::Single;
    std::size_t activeSlot = 0;
    float twoColumnsX = 0.5F;
    float twoRowsY = 0.5F;
    scene_viewport::SplitRatios threeRatios{};
    scene_viewport::SplitRatios fourRatios{};
    std::array<ViewportRenderMode, kViewportSlotCount> renderModes{
        ViewportRenderMode::Lit, ViewportRenderMode::Wireframe, ViewportRenderMode::Wireframe,
        ViewportRenderMode::Wireframe};
    std::array<ViewportCameraState, kViewportSlotCount> cameras{{
        {},
        {.position = {0, 20, 0}, .projection = ViewportProjection::Top, .focusDistance = 20},
        {.position = {0, 0, 20}, .projection = ViewportProjection::Front, .focusDistance = 20},
        {.position = {20, 0, 0}, .projection = ViewportProjection::Right, .focusDistance = 20},
    }};

    auto operator==(const ViewportWorkspaceState&) const -> bool = default;
};

[[nodiscard]] auto ValidateViewportWorkspaceState(const ViewportWorkspaceState& state)
    -> Result<void>;

} // namespace duct::editor
