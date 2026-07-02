#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"

#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <optional>

namespace duct::render_runtime {
class RenderRuntimeInstance;
} // namespace duct::render_runtime

namespace duct::editor_framework {
class ViewportPanel;
} // namespace duct::editor_framework

namespace duct::editor {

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

    [[nodiscard]] auto ApplyObservedViewportSize(
        const editor_framework::ViewportPanel* viewportPanel,
        render_runtime::RenderRuntimeInstance& scenePreview) -> Result<void>;

    [[nodiscard]] auto BuildCurrentCameraView() const -> Result<scene::SceneCameraView>;

    [[nodiscard]] auto BuildAnalyticGridOverlayConfig(
        const imgui_theme::EditorThemeRuntimeStore& theme) const
        -> Result<render_overlays::AnalyticGridOverlayConfig>;

  private:
    EditorViewportCameraState camera_{};
    std::optional<EditorViewportSize> lastValidCameraSize_;
    render_overlays::AnalyticGridOverlayConfig gridConfig_{};
};

} // namespace duct::editor
