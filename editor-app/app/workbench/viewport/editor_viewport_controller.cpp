#include "editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/ui/editor_framework/viewport_panel.h"

#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto ResolveThemeColor(const imgui_theme::EditorThemeRuntimeStore& theme,
                                     imgui_theme::EditorColorRole role, const char* label)
    -> Result<math::float4> {
    auto color = imgui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<math::float4>::Err(color.GetError(), std::string(label) + ": " +
                                                               std::string(color.GetMessage()));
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

auto EditorViewportController::SubmitSceneCameraView(
    render_runtime::RenderRuntimeInstance& scenePreview) -> Result<void> {
    if (!lastValidCameraSize_.has_value()) {
        return scenePreview.SetExternalCameraView(scene::SceneCameraView{});
    }

    auto view = BuildEditorSceneCameraView(camera_, lastValidCameraSize_->width,
                                           lastValidCameraSize_->height);
    if (view.IsErr()) {
        return Result<void>::Err(view.GetError(), std::string(view.GetMessage()));
    }
    return scenePreview.SetExternalCameraView(view.Unwrap());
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

    lastValidCameraSize_ = EditorViewportSize{.width = panelW, .height = panelH};
}

auto EditorViewportController::ApplyViewportRenderSize(
    render_runtime::RenderRuntimeInstance& scenePreview, std::uint32_t fallbackWidth,
    std::uint32_t fallbackHeight) -> Result<EditorViewportSize> {
    EditorViewportSize target{.width = fallbackWidth, .height = fallbackHeight};
    if (lastValidCameraSize_.has_value()) {
        target = *lastValidCameraSize_;
    }
    if (target.width == 0 || target.height == 0) {
        return Result<EditorViewportSize>::Err(
            ErrorCode::InvalidData,
            "Editor viewport render size requires a non-zero observed or fallback size");
    }

    lastValidCameraSize_ = target;
    if (lastAppliedRenderSize_.has_value() && lastAppliedRenderSize_->width == target.width &&
        lastAppliedRenderSize_->height == target.height) {
        return Result<EditorViewportSize>::Ok(target);
    }

    auto resized = scenePreview.SetViewportRenderSize(target.width, target.height);
    if (resized.IsErr()) {
        return Result<EditorViewportSize>::Err(resized.GetError(),
                                               std::string(resized.GetMessage()));
    }
    lastAppliedRenderSize_ = target;
    return Result<EditorViewportSize>::Ok(target);
}

auto EditorViewportController::BuildCurrentCameraView() const -> Result<scene::SceneCameraView> {
    if (!lastValidCameraSize_.has_value()) {
        return Result<scene::SceneCameraView>::Err(ErrorCode::InvalidData,
                                                   "Editor viewport camera size is not available");
    }
    return BuildEditorSceneCameraView(camera_, lastValidCameraSize_->width,
                                      lastValidCameraSize_->height);
}

auto EditorViewportController::BuildAnalyticGridOverlayConfig(
    const imgui_theme::EditorThemeRuntimeStore& theme) const
    -> Result<render_overlays::AnalyticGridOverlayConfig> {
    auto config = gridConfig_;
    auto minor = ResolveThemeColor(theme, imgui_theme::EditorColorRole::GridMinor,
                                   "Editor grid minor color");
    if (minor.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            minor.GetError(), std::string(minor.GetMessage()));
    }
    auto major = ResolveThemeColor(theme, imgui_theme::EditorColorRole::GridMajor,
                                   "Editor grid major color");
    if (major.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            major.GetError(), std::string(major.GetMessage()));
    }
    auto axisX =
        ResolveThemeColor(theme, imgui_theme::EditorColorRole::GizmoX, "Editor grid X axis color");
    if (axisX.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            axisX.GetError(), std::string(axisX.GetMessage()));
    }
    auto axisZ =
        ResolveThemeColor(theme, imgui_theme::EditorColorRole::GizmoZ, "Editor grid Z axis color");
    if (axisZ.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            axisZ.GetError(), std::string(axisZ.GetMessage()));
    }

    config.minorColor = render_overlays::ToAnalyticGridOverlayColor(minor.Unwrap());
    config.majorColor = render_overlays::ToAnalyticGridOverlayColor(major.Unwrap());
    config.axisXColor = render_overlays::ToAnalyticGridOverlayColor(axisX.Unwrap());
    config.axisZColor = render_overlays::ToAnalyticGridOverlayColor(axisZ.Unwrap());
    auto validation = render_overlays::ValidateAnalyticGridOverlayConfig(config);
    if (validation.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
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
