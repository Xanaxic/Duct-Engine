#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor {

struct SceneViewportCapabilities {
    bool layoutControl = false;
    bool splitLayoutControl = true;
    bool wireframeShading = false;
};

struct SceneProjectorInput {
    ProductFrameView frame{};
    ViewportWorkspaceState uiState{};
    SceneViewportCapabilities capabilities{};
    std::array<render::IndirectLightingView, kViewportSlotCount> indirectLightingViews{};
    std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures{};
};

struct SceneProjectionView {
    scene_viewport::Model viewport{};
    std::span<const scene_viewport::TextureSlot> textures{};
};

class SceneProjection final {
  public:
    [[nodiscard]] static auto Project(const SceneProjectorInput& input) -> Result<SceneProjection>;

    SceneProjection(const SceneProjection&) = delete;
    auto operator=(const SceneProjection&) -> SceneProjection& = delete;
    SceneProjection(SceneProjection&& other) noexcept;
    auto operator=(SceneProjection&& other) noexcept -> SceneProjection&;

    [[nodiscard]] auto View() const noexcept -> SceneProjectionView;

  private:
    SceneProjection() = default;
    void RebuildViews() noexcept;

    ViewportWorkspaceState uiState_{};
    SceneViewportCapabilities capabilities_{};
    std::array<render::IndirectLightingView, kViewportSlotCount> indirectLightingViews_{};
    std::array<scene_viewport::CellModel, kViewportSlotCount> cells_{};
    std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures_{};
    std::array<std::string, kViewportSlotCount> textureUnavailableReasons_{};
    std::string toolLabel_;
    std::string coordinateSummary_;
    std::array<std::string, 3> stats_{};
    std::array<std::string_view, 3> statViews_{};
};

} // namespace duct::editor
