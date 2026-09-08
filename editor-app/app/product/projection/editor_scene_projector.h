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
    SceneViewportLayoutMode layoutMode = SceneViewportLayoutMode::Single;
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
    SceneViewportTextureSlot texture{};
};

struct SceneProjectionView {
    SceneViewportModel viewport{};
    SceneViewportTextureSlot texture{};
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
    SceneViewportTransportState transport_ = SceneViewportTransportState::Stopped;
    SceneViewportTextureSlot texture_{};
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
