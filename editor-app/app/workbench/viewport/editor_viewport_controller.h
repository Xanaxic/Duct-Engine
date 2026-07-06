#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"

#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace duct::render_runtime {
class RenderRuntimeInstance;
} // namespace duct::render_runtime

namespace duct::editor_framework {
class ViewportPanel;
} // namespace duct::editor_framework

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

    [[nodiscard]] auto SubmitSceneCameraView(render_runtime::RenderRuntimeInstance& scenePreview)
        -> Result<void>;

    void ObserveViewportPanelSize(const editor_framework::ViewportPanel* viewportPanel) noexcept;

    [[nodiscard]] auto ApplyViewportRenderSize(render_runtime::RenderRuntimeInstance& scenePreview,
                                               std::uint32_t fallbackWidth,
                                               std::uint32_t fallbackHeight)
        -> Result<EditorViewportSize>;

    [[nodiscard]] auto BuildCurrentCameraView() const -> Result<scene::SceneCameraView>;

    [[nodiscard]] auto
    BuildAnalyticGridOverlayConfig(const imgui_theme::EditorThemeRuntimeStore& theme) const
        -> Result<render_overlays::AnalyticGridOverlayConfig>;

    void RecordPreviewDeviceLost(std::string_view message);
    void ClearPreviewDiagnostic() noexcept;
    [[nodiscard]] auto PreviewDiagnostic() const noexcept -> const EditorViewportPreviewDiagnostic&;

  private:
    EditorViewportCameraState camera_{};
    std::optional<EditorViewportSize> lastValidCameraSize_;
    std::optional<EditorViewportSize> lastAppliedRenderSize_;
    render_overlays::AnalyticGridOverlayConfig gridConfig_{};
    EditorViewportPreviewDiagnostic previewDiagnostic_{};
};

} // namespace duct::editor
