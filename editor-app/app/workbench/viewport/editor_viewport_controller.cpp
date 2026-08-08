#include "editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/ui/editor_framework/viewport_panel.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto ResolveThemeColor(const ui_theme::UiThemeRuntimeStore& theme,
                                     ui_theme::UiColorRole role, const char* label)
    -> Result<math::float4> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(), std::string(label));
    }
    return color;
}

} // namespace

auto EditorViewportController::BuildScenePreviewCreateOptions() noexcept
    -> render_runtime::RenderRuntimeCreateOptions {
    render_runtime::RenderRuntimeCreateOptions options;
    options.output = render_runtime::RuntimeViewportOutput::ViewportTexture;
    options.bootstrapSampleScene = false;
    options.cameraSource = render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    options.environmentPolicy = render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;
    options.preserveSceneDepth = true;
    return options;
}

auto EditorViewportController::BuildPreviewEnvironmentOverride() noexcept
    -> render_runtime::RenderRuntimeEnvironmentOverride {
    return render_runtime::RenderRuntimeEnvironmentOverride{
        .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId,
        .drawSkybox = false,
    };
}

auto EditorViewportController::BuildPreviewClearColor() noexcept -> rhi::ClearColor {
    return rhi::ClearColor{0.045F, 0.048F, 0.052F, 1.0F};
}

auto EditorViewportController::Camera() noexcept -> EditorViewportCameraState& {
    return camera_;
}

auto EditorViewportController::Camera() const noexcept -> const EditorViewportCameraState& {
    return camera_;
}

auto EditorViewportController::LastValidCameraSize() const noexcept
    -> const std::optional<EditorViewportSize>& {
    return lastValidCameraSize_;
}

auto EditorViewportController::CurrentPane() const noexcept
    -> const std::optional<EditorViewportPaneObservation>& {
    return currentPane_;
}

auto EditorViewportController::SubmitSceneCameraView(
    render_runtime::RenderRuntimeInstance& scenePreview) -> Result<void> {
    if (!lastValidCameraSize_.has_value()) {
        return scenePreview.SetExternalCameraView(scene::SceneCameraView{});
    }

    auto view = BuildEditorSceneCameraView(camera_, lastValidCameraSize_->width,
                                           lastValidCameraSize_->height);
    if (view.IsErr()) {
        return Result<void>::Err(std::move(view).TakeError());
    }
    return scenePreview.SetExternalCameraView(view.Unwrap());
}

void EditorViewportController::BeginViewportLayoutFrame() noexcept {
    currentFrameRenderSize_.reset();
    currentPane_.reset();
}

void EditorViewportController::ObserveViewportPanelSize(
    const editor_framework::ViewportPanel* viewportPanel) noexcept {
    if (viewportPanel == nullptr) {
        return;
    }
    const std::uint32_t panelW = viewportPanel->ContentWidth();
    const std::uint32_t panelH = viewportPanel->ContentHeight();
    if (panelW == 0 || panelH == 0) {
        return;
    }

    currentFrameRenderSize_ = EditorViewportSize{.width = panelW, .height = panelH};
    lastValidCameraSize_ = currentFrameRenderSize_;
}

auto EditorViewportController::ObserveViewportPane(EditorPaneInstanceId pane,
                                                   platform::WindowId window,
                                                   const EditorSceneViewportPaneGeometry& geometry)
    -> Result<void> {
    if (!pane.IsValid() || !window.IsValid() || !geometry.dockHost.IsValid() ||
        !geometry.dockPane.IsValid() || !geometry.platformViewport.IsValid() || !geometry.visible ||
        !std::isfinite(geometry.imageRect.min.x) || !std::isfinite(geometry.imageRect.min.y) ||
        !std::isfinite(geometry.imageRect.max.x) || !std::isfinite(geometry.imageRect.max.y) ||
        geometry.imageRect.Width() <= 0.0F || geometry.imageRect.Height() <= 0.0F ||
        !std::isfinite(geometry.dpiScale) || geometry.dpiScale <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor viewport pane observation requires visible host and image geometry",
            duct::ErrorSubsystem::Editor);
    }
    const auto physicalWidth = static_cast<std::uint32_t>(
        std::max(1.0F, std::round(geometry.imageRect.Width() * geometry.dpiScale)));
    const auto physicalHeight = static_cast<std::uint32_t>(
        std::max(1.0F, std::round(geometry.imageRect.Height() * geometry.dpiScale)));
    const EditorViewportSize renderSize{.width = physicalWidth, .height = physicalHeight};
    const bool candidateActive = geometry.imageFocused || geometry.imageHovered ||
                                 geometry.paneFocused || geometry.paneHovered;
    const bool currentActive =
        currentPane_.has_value() &&
        (currentPane_->geometry.imageFocused || currentPane_->geometry.imageHovered ||
         currentPane_->geometry.paneFocused || currentPane_->geometry.paneHovered);
    if (!currentPane_.has_value() || currentPane_->pane == pane ||
        (candidateActive && !currentActive)) {
        currentPane_ = EditorViewportPaneObservation{
            .pane = pane,
            .window = window,
            .geometry = geometry,
            .renderSize = renderSize,
        };
        currentFrameRenderSize_ = renderSize;
        lastValidCameraSize_ = renderSize;
    }
    return Result<void>::Ok();
}

auto EditorViewportController::ApplyViewportRenderSize(
    render_runtime::RenderRuntimeInstance& scenePreview, std::uint32_t fallbackWidth,
    std::uint32_t fallbackHeight) -> Result<EditorViewportSize> {
    EditorViewportSize target{.width = fallbackWidth, .height = fallbackHeight};
    if (currentFrameRenderSize_.has_value()) {
        target = *currentFrameRenderSize_;
    }
    if (target.width == 0 || target.height == 0) {
        return Result<EditorViewportSize>::Err(
            ErrorCode::InvalidData,
            "Editor viewport render size requires a non-zero observed or fallback size",
            duct::ErrorSubsystem::Editor);
    }

    lastValidCameraSize_ = target;
    if (lastAppliedRenderSize_.has_value() && lastAppliedRenderSize_->width == target.width &&
        lastAppliedRenderSize_->height == target.height) {
        return Result<EditorViewportSize>::Ok(target);
    }

    auto resized = scenePreview.SetViewportRenderSize(target.width, target.height);
    if (resized.IsErr()) {
        return Result<EditorViewportSize>::Err(std::move(resized).TakeError());
    }
    lastAppliedRenderSize_ = target;
    return Result<EditorViewportSize>::Ok(target);
}

auto EditorViewportController::BuildCurrentCameraView() const -> Result<scene::SceneCameraView> {
    if (!lastValidCameraSize_.has_value()) {
        return Result<scene::SceneCameraView>::Err(ErrorCode::InvalidData,
                                                   "Editor viewport camera size is not available",
                                                   duct::ErrorSubsystem::Editor);
    }
    return BuildEditorSceneCameraView(camera_, lastValidCameraSize_->width,
                                      lastValidCameraSize_->height);
}

auto EditorViewportController::BuildAnalyticGridOverlayConfig(
    const ui_theme::UiThemeRuntimeStore& theme) const
    -> Result<render_overlays::AnalyticGridOverlayConfig> {
    auto config = gridConfig_;
    auto minor =
        ResolveThemeColor(theme, ui_theme::UiColorRole::GridMinor, "Editor grid minor color");
    if (minor.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            std::move(minor).TakeError());
    }
    auto major =
        ResolveThemeColor(theme, ui_theme::UiColorRole::GridMajor, "Editor grid major color");
    if (major.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            std::move(major).TakeError());
    }
    auto axisX =
        ResolveThemeColor(theme, ui_theme::UiColorRole::GizmoX, "Editor grid X axis color");
    if (axisX.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            std::move(axisX).TakeError());
    }
    auto axisZ =
        ResolveThemeColor(theme, ui_theme::UiColorRole::GizmoZ, "Editor grid Z axis color");
    if (axisZ.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            std::move(axisZ).TakeError());
    }

    config.minorColor = render_overlays::ToAnalyticGridOverlayColor(minor.Unwrap());
    config.majorColor = render_overlays::ToAnalyticGridOverlayColor(major.Unwrap());
    config.axisXColor = render_overlays::ToAnalyticGridOverlayColor(axisX.Unwrap());
    config.axisZColor = render_overlays::ToAnalyticGridOverlayColor(axisZ.Unwrap());
    auto validation = render_overlays::ValidateAnalyticGridOverlayConfig(config);
    if (validation.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            std::move(validation).TakeError());
    }
    return Result<render_overlays::AnalyticGridOverlayConfig>::Ok(config);
}

void EditorViewportController::RecordPreviewDeviceLost(std::string_view message) {
    previewDiagnostic_ = EditorViewportPreviewDiagnostic{
        .state = EditorViewportPreviewDiagnosticState::DeviceLost,
        .message = std::string(message),
        .previewEnvironmentInvalidated = true,
        .rebuildDeferred = true,
    };
}

void EditorViewportController::ClearPreviewDiagnostic() noexcept {
    previewDiagnostic_ = EditorViewportPreviewDiagnostic{};
}

auto EditorViewportController::PreviewDiagnostic() const noexcept
    -> const EditorViewportPreviewDiagnostic& {
    return previewDiagnostic_;
}

} // namespace duct::editor
