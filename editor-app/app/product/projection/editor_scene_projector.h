#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor {

enum class EditorSceneViewportView : std::uint8_t {
    Perspective,
    Top,
    Front,
    Side,
};

struct EditorSceneViewportUiState {
    EditorSceneViewportLayoutMode layoutMode = EditorSceneViewportLayoutMode::Single;
    EditorSceneViewportView activeView = EditorSceneViewportView::Perspective;
};

struct EditorSceneViewportCapabilities {
    bool layoutControl = false;
    bool transportControls = false;
};

struct EditorSceneProjectorInput {
    EditorProductFrameView frame{};
    EditorSceneViewportUiState uiState{};
    EditorSceneViewportCapabilities capabilities{};
    EditorSceneViewportTextureSlot texture{};
};

struct EditorSceneProjectionView {
    EditorSceneViewportModel viewport{};
    EditorSceneViewportTextureSlot texture{};
};

class EditorSceneProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorSceneProjectorInput& input)
        -> Result<EditorSceneProjection>;

    EditorSceneProjection(const EditorSceneProjection&) = delete;
    auto operator=(const EditorSceneProjection&) -> EditorSceneProjection& = delete;
    EditorSceneProjection(EditorSceneProjection&& other) noexcept;
    auto operator=(EditorSceneProjection&& other) noexcept -> EditorSceneProjection&;

    [[nodiscard]] auto View() const noexcept -> EditorSceneProjectionView;

  private:
    EditorSceneProjection() = default;
    void RebuildViews() noexcept;

    EditorSceneViewportUiState uiState_{};
    EditorSceneViewportCapabilities capabilities_{};
    EditorSceneViewportTransportState transport_ = EditorSceneViewportTransportState::Stopped;
    EditorSceneViewportTextureSlot texture_{};
    std::string textureUnavailableReason_;
    std::string toolLabel_;
    std::string coordinateSummary_;
    std::array<std::string, 3> stats_{};
    std::array<std::string_view, 3> statViews_{};
};

[[nodiscard]] auto IsValidEditorSceneViewportView(EditorSceneViewportView view) noexcept -> bool;
[[nodiscard]] auto ValidateEditorSceneViewportUiState(const EditorSceneViewportUiState& state)
    -> Result<void>;

} // namespace duct::editor
