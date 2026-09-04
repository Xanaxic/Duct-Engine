#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace duct::render_runtime {
class RenderRuntimeInstance;
} // namespace duct::render_runtime

namespace duct::editor {

enum class EditorViewportPreviewDiagnosticState : std::uint8_t {
    Ready,
    DeviceLost,
};

struct EditorViewportPreviewDiagnostic {
    EditorViewportPreviewDiagnosticState state = EditorViewportPreviewDiagnosticState::Ready;
    std::string message;
    bool previewEnvironmentInvalidated = false;
    bool rebuildDeferred = false;
};

struct EditorViewportPaneObservation {
    platform::WindowId window;
    EditorSceneViewportPaneGeometry geometry{};
    EditorViewportSize renderSize{};
};

class EditorViewportController {
  public:
    [[nodiscard]] static auto BuildScenePreviewCreateOptions() noexcept
        -> render_runtime::RenderRuntimeCreateOptions;

    [[nodiscard]] static auto BuildPreviewEnvironmentOverride() noexcept
        -> render_runtime::RenderRuntimeEnvironmentOverride;

    [[nodiscard]] static auto BuildPreviewClearColor() noexcept -> rhi::ClearColor;

    [[nodiscard]] auto Camera() noexcept -> EditorViewportCameraState&;
    [[nodiscard]] auto Camera() const noexcept -> const EditorViewportCameraState&;

    [[nodiscard]] auto LastValidCameraSize() const noexcept
        -> const std::optional<EditorViewportSize>&;
    [[nodiscard]] auto CurrentPane() const noexcept
        -> const std::optional<EditorViewportPaneObservation>&;

    [[nodiscard]] static auto MakeRenderSize(float logicalWidth, float logicalHeight,
                                             float dpiScale) -> Result<EditorViewportSize>;
    [[nodiscard]] auto BuildCameraView(const EditorViewportSize& renderSize) const
        -> Result<scene::SceneCameraView>;

    [[nodiscard]] auto SubmitSceneCameraView(render_runtime::RenderRuntimeInstance& scenePreview)
        -> Result<void>;

    void BeginViewportLayoutFrame() noexcept;
    void ClearViewportInputOwnership() noexcept;
    /// Pointer-down ownership of Viewport keyboard. Image hit grants it; any other
    /// pointer-down releases it. Draw observation does not assign this bit.
    void SetViewportKeyboardOwned(bool owned) noexcept;
    [[nodiscard]] auto LastImageFocused() const noexcept -> bool;
    [[nodiscard]] auto LastPaneHovered() const noexcept -> bool;
    [[nodiscard]] auto ObserveViewportPane(platform::WindowId window,
                                           const EditorSceneViewportPaneGeometry& geometry)
        -> Result<void>;

    [[nodiscard]] auto ApplyViewportRenderSize(render_runtime::RenderRuntimeInstance& scenePreview,
                                               std::uint32_t fallbackWidth,
                                               std::uint32_t fallbackHeight)
        -> Result<EditorViewportSize>;

    [[nodiscard]] auto BuildCurrentCameraView() const -> Result<scene::SceneCameraView>;

    [[nodiscard]] auto
    BuildAnalyticGridOverlayConfig(const ui_theme::UiThemeRuntimeStore& theme) const
        -> Result<render_overlays::AnalyticGridOverlayConfig>;
    [[nodiscard]] auto BuildSelectionOutlineConfig(const ui_theme::UiThemeRuntimeStore& theme) const
        -> Result<render_overlays::EditorSelectionOutlineConfig>;

    void RecordPreviewDeviceLost(std::string_view message);
    void ClearPreviewDiagnostic() noexcept;
    [[nodiscard]] auto PreviewDiagnostic() const noexcept -> const EditorViewportPreviewDiagnostic&;

  private:
    EditorViewportCameraState camera_{};
    std::optional<EditorViewportSize> lastValidCameraSize_;
    std::optional<EditorViewportSize> currentFrameRenderSize_;
    std::optional<EditorViewportSize> lastAppliedRenderSize_;
    std::optional<EditorViewportPaneObservation> currentPane_;
    bool lastImageFocused_ = false;
    bool lastPaneHovered_ = false;
    render_overlays::AnalyticGridOverlayConfig gridConfig_{};
    EditorViewportPreviewDiagnostic previewDiagnostic_{};
};

} // namespace duct::editor
