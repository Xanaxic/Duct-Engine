#include "editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/ui/dgui/dgui_layout.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace duct::editor {

namespace {

constexpr float kSelectionOutlineOccludedColorScale = 0.36F;
constexpr float kSelectionOutlineOccludedAlpha = 0.42F;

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

auto ViewportController::BuildScenePreviewCreateOptions() noexcept
    -> render_runtime::RenderRuntimeCreateOptions {
    render_runtime::RenderRuntimeCreateOptions options;
    options.output = render_runtime::RuntimeViewportOutput::ViewportTexture;
    options.cameraSource = render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    options.environmentPolicy = render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;
    options.preserveSceneDepth = true;
    return options;
}

auto ViewportController::BuildPreviewEnvironmentOverride() noexcept
    -> render_runtime::RenderRuntimeEnvironmentOverride {
    return render_runtime::RenderRuntimeEnvironmentOverride{
        .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId,
        .drawSkybox = false,
    };
}

auto ViewportController::BuildPreviewClearColor() noexcept -> rhi::ClearColor {
    return rhi::ClearColor{0.045F, 0.048F, 0.052F, 1.0F};
}

auto ViewportController::Camera() noexcept -> ViewportCameraState& {
    return camera_;
}

auto ViewportController::Camera() const noexcept -> const ViewportCameraState& {
    return camera_;
}

auto ViewportController::LastValidCameraSize() const noexcept
    -> const std::optional<ViewportSize>& {
    return lastValidCameraSize_;
}

auto ViewportController::CurrentPane() const noexcept
    -> const std::optional<ViewportPaneObservation>& {
    return currentPane_;
}

auto ViewportController::MakeRenderSize(float logicalWidth, float logicalHeight,
                                              float dpiScale) -> Result<ViewportSize> {
    if (!std::isfinite(logicalWidth) || !std::isfinite(logicalHeight) || !std::isfinite(dpiScale) ||
        logicalWidth <= 0.0F || logicalHeight <= 0.0F || dpiScale <= 0.0F) {
        return Result<ViewportSize>::Err(
            ErrorCode::InvalidData,
            "Editor viewport render size requires finite positive logical size and DPI",
            duct::ErrorSubsystem::Editor);
    }
    const auto physicalWidth =
        static_cast<std::uint32_t>(std::max(1.0F, std::round(logicalWidth * dpiScale)));
    const auto physicalHeight =
        static_cast<std::uint32_t>(std::max(1.0F, std::round(logicalHeight * dpiScale)));
    return Result<ViewportSize>::Ok(
        ViewportSize{.width = physicalWidth, .height = physicalHeight});
}

auto ViewportController::BuildCameraView(const ViewportSize& renderSize) const
    -> Result<scene::SceneCameraView> {
    return BuildSceneCameraView(camera_, renderSize.width, renderSize.height);
}

auto ViewportController::SubmitSceneCameraView() -> Result<scene::SceneCameraView> {
    if (!lastValidCameraSize_.has_value()) {
        return Result<scene::SceneCameraView>::Ok(scene::SceneCameraView{});
    }

    return BuildCameraView(*lastValidCameraSize_);
}

void ViewportController::BeginViewportLayoutFrame() noexcept {
    currentFrameRenderSize_.reset();
    currentPane_.reset();
}

void ViewportController::ClearViewportInputOwnership() noexcept {
    lastImageFocused_ = false;
    lastPaneHovered_ = false;
}

void ViewportController::SetViewportKeyboardOwned(bool owned) noexcept {
    lastImageFocused_ = owned;
}

auto ViewportController::LastImageFocused() const noexcept -> bool {
    return lastImageFocused_;
}

auto ViewportController::LastPaneHovered() const noexcept -> bool {
    return lastPaneHovered_;
}

auto ViewportController::ObserveViewportPane(platform::WindowId window,
                                                   const SceneViewportPaneGeometry& geometry)
    -> Result<void> {
    if (!window.IsValid() || !geometry.visible || !dgui::IsFiniteNonEmptyRect(geometry.imageRect) ||
        !std::isfinite(geometry.dpiScale) || geometry.dpiScale <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor viewport observation requires a window and visible image geometry",
            duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(
        const auto renderSize,
        MakeRenderSize(geometry.imageRect.Width(), geometry.imageRect.Height(), geometry.dpiScale));
    currentPane_ = ViewportPaneObservation{
        .window = window,
        .geometry = geometry,
        .renderSize = renderSize,
    };
    currentFrameRenderSize_ = renderSize;
    lastValidCameraSize_ = renderSize;
    // Keyboard ownership is assigned on pointer-down, not copied from draw-time DGUI focus.
    lastPaneHovered_ = geometry.imageHovered || geometry.paneHovered;
    return Result<void>::Ok();
}

auto ViewportController::ApplyViewportRenderSize(std::uint32_t fallbackWidth,
                                                       std::uint32_t fallbackHeight)
    -> Result<ViewportSize> {
    ViewportSize target{.width = fallbackWidth, .height = fallbackHeight};
    if (currentFrameRenderSize_.has_value()) {
        target = *currentFrameRenderSize_;
    }
    if (target.width == 0 || target.height == 0) {
        return Result<ViewportSize>::Err(
            ErrorCode::InvalidData,
            "Editor viewport render size requires a non-zero observed or fallback size",
            duct::ErrorSubsystem::Editor);
    }

    lastValidCameraSize_ = target;
    return Result<ViewportSize>::Ok(target);
}

auto ViewportController::BuildCurrentCameraView() const -> Result<scene::SceneCameraView> {
    if (!lastValidCameraSize_.has_value()) {
        return Result<scene::SceneCameraView>::Err(ErrorCode::InvalidData,
                                                   "Editor viewport camera size is not available",
                                                   duct::ErrorSubsystem::Editor);
    }
    return BuildCameraView(*lastValidCameraSize_);
}

auto ViewportController::BuildAnalyticGridOverlayConfig(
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

auto ViewportController::BuildSelectionOutlineConfig(
    const ui_theme::UiThemeRuntimeStore& theme) const
    -> Result<render_overlays::EditorSelectionOutlineConfig> {
    auto selectionColor = ResolveThemeColor(theme, ui_theme::UiColorRole::SelectionOutline,
                                            "Editor selection outline color");
    if (selectionColor.IsErr()) {
        return Result<render_overlays::EditorSelectionOutlineConfig>::Err(
            std::move(selectionColor).TakeError());
    }
    const auto visible = selectionColor.Unwrap();
    render_overlays::EditorSelectionOutlineConfig config;
    config.visibleColor = visible;
    config.occludedColor = {
        visible.x * kSelectionOutlineOccludedColorScale,
        visible.y * kSelectionOutlineOccludedColorScale,
        visible.z * kSelectionOutlineOccludedColorScale,
        kSelectionOutlineOccludedAlpha,
    };
    auto validation = render_overlays::ValidateEditorSelectionOutlineConfig(config);
    if (validation.IsErr()) {
        return Result<render_overlays::EditorSelectionOutlineConfig>::Err(
            std::move(validation).TakeError());
    }
    return Result<render_overlays::EditorSelectionOutlineConfig>::Ok(config);
}

void ViewportController::RecordPreviewDeviceLost(std::string_view message) {
    previewDiagnostic_ = ViewportPreviewDiagnostic{
        .state = ViewportPreviewDiagnosticState::DeviceLost,
        .message = std::string(message),
        .previewEnvironmentInvalidated = true,
        .rebuildDeferred = true,
    };
}

void ViewportController::ClearPreviewDiagnostic() noexcept {
    previewDiagnostic_ = ViewportPreviewDiagnostic{};
}

auto ViewportController::PreviewDiagnostic() const noexcept
    -> const ViewportPreviewDiagnostic& {
    return previewDiagnostic_;
}

} // namespace duct::editor
