#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor {

enum class SceneViewportView : std::uint8_t {
    Perspective,
    Top,
    Front,
    Side,
};

struct SceneViewportUiState {
    scene_viewport::LayoutMode layoutMode = scene_viewport::LayoutMode::Single;
    SceneViewportView activeView = SceneViewportView::Perspective;
};

struct SceneViewportCapabilities {
    bool layoutControl = false;
    bool transportControls = false;
};

struct SceneProjectorInput {
    ProductFrameView frame{};
    SceneViewportUiState uiState{};
    SceneViewportCapabilities capabilities{};
    scene_viewport::TextureSlot texture{};
};

struct SceneProjectionView {
    scene_viewport::Model viewport{};
    scene_viewport::TextureSlot texture{};
};

class SceneProjection final {
  public:
    [[nodiscard]] static auto Project(const SceneProjectorInput& input)
        -> Result<SceneProjection>;

    SceneProjection(const SceneProjection&) = delete;
    auto operator=(const SceneProjection&) -> SceneProjection& = delete;
    SceneProjection(SceneProjection&& other) noexcept;
    auto operator=(SceneProjection&& other) noexcept -> SceneProjection&;

    [[nodiscard]] auto View() const noexcept -> SceneProjectionView;

  private:
    SceneProjection() = default;
    void RebuildViews() noexcept;

    SceneViewportUiState uiState_{};
    SceneViewportCapabilities capabilities_{};
    scene_viewport::TransportState transport_ = scene_viewport::TransportState::Stopped;
    scene_viewport::TextureSlot texture_{};
    std::string textureUnavailableReason_;
    std::string toolLabel_;
    std::string coordinateSummary_;
    std::array<std::string, 3> stats_{};
    std::array<std::string_view, 3> statViews_{};
};

[[nodiscard]] auto IsValidSceneViewportView(SceneViewportView view) noexcept -> bool;
[[nodiscard]] auto ValidateSceneViewportUiState(const SceneViewportUiState& state)
    -> Result<void>;

} // namespace duct::editor
