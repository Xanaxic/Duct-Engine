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

[[nodiscard]] auto ResolveThemeColor(const ui_theme::RuntimeStore& theme, ui_theme::ColorRole role,
                                     const char* label) -> Result<math::float4> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(), std::string(label));
    }
    return color;
}

} // namespace

auto ValidateViewportWorkspaceState(const ViewportWorkspaceState& state) -> Result<void> {
    const auto count = scene_viewport::VisibleCellCount(state.layoutMode);
    if (count == 0 || state.activeSlot >= count) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Viewport layout or active slot is invalid",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& camera : state.cameras) {
        auto view = BuildSceneCameraView(camera, 1, 1);
        if (view.IsErr())
            return Result<void>::Err(std::move(view).TakeError());
    }
    return Result<void>::Ok();
}

auto ViewportController::ViewCount() const noexcept -> std::size_t {
    return scene_viewport::VisibleCellCount(state_.layoutMode);
}

auto ViewportController::OutputId(std::size_t slot) -> render::OutputId {
    return render::OutputId{"editor.viewport." + std::to_string(slot)};
}

auto ViewportController::RestoreState(const ViewportWorkspaceState& state) -> Result<void> {
    DUCT_TRY(ValidateViewportWorkspaceState(state));
    state_ = state;
    for (auto& camera : state_.cameras)
        camera.focusDistance = std::max(camera.focusDistance, kMinimumViewportFocusDistance);
    persistedState_ = state_;
    views_ = {};
    return Result<void>::Ok();
}

auto ViewportController::SetLayout(scene_viewport::LayoutMode mode) -> Result<void> {
    if (!scene_viewport::IsValidLayoutMode(mode)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Viewport layout is invalid",
                                 ErrorSubsystem::Editor);
    }
    state_.layoutMode = mode;
    if (state_.activeSlot >= ViewCount())
        state_.activeSlot = 0;
    for (std::size_t slot = ViewCount(); slot < views_.size(); ++slot) {
        views_[slot].pane.reset();
        views_[slot].currentFrameRenderSize.reset();
        views_[slot].hovered = false;
    }
    return Result<void>::Ok();
}

auto ViewportController::Activate(std::size_t slot) -> Result<void> {
    if (slot >= ViewCount()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Viewport slot is not visible",
                                 ErrorSubsystem::Editor);
    }
    state_.activeSlot = slot;
    return Result<void>::Ok();
}

auto ViewportController::SetProjection(std::size_t slot, ViewportProjection projection)
    -> Result<void> {
    if (slot >= ViewCount() || !IsValidViewportProjection(projection)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Viewport projection or slot is invalid",
                                 ErrorSubsystem::Editor);
    }
    auto next = state_.cameras[slot];
    if (!std::isfinite(next.focusDistance)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Viewport focus distance must be finite",
                                 ErrorSubsystem::Editor);
    }
    next.focusDistance = std::max(next.focusDistance, kMinimumViewportFocusDistance);
    if (next.projection == projection) {
        state_.cameras[slot] = next;
        return Result<void>::Ok();
    }
    const auto focus = next.position + BuildViewportCameraAxes(next).forward * next.focusDistance;
    // Before a pane is observed, the camera uses the same unit aspect as state validation.
    const auto size = views_[slot].lastValidCameraSize.value_or(ViewportSize{1, 1});
    const float aspect = static_cast<float>(size.width) / static_cast<float>(size.height);
    const float verticalFov = VerticalFovFromHorizontal(next.horizontalFovRadians, aspect);
    const float heightPerDistance = 2.0F * math::Tan(verticalFov * 0.5F);
    if (next.projection == ViewportProjection::Perspective) {
        next.orthographicHeight = next.focusDistance * heightPerDistance;
    } else if (projection == ViewportProjection::Perspective) {
        next.focusDistance =
            std::max(next.orthographicHeight / heightPerDistance, kMinimumViewportFocusDistance);
    }
    next.projection = projection;
    next.position = focus - BuildViewportCameraAxes(next).forward * next.focusDistance;
    auto valid = BuildSceneCameraView(next, size.width, size.height);
    if (valid.IsErr())
        return Result<void>::Err(std::move(valid).TakeError());
    state_.cameras[slot] = next;
    return Result<void>::Ok();
}

auto ViewportController::BuildScenePreviewCreateOptions() noexcept
    -> render_runtime::CreateOptions {
    render_runtime::CreateOptions options;
    options.output = render_runtime::ViewportOutput::ViewportTexture;
    options.cameraSource = render_runtime::CameraSource::ExternalSceneCameraView;
    options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    options.preserveSceneDepth = true;
    return options;
}

auto ViewportController::BuildPreviewEnvironmentOverride() noexcept
    -> render_runtime::EnvironmentOverride {
    return render_runtime::EnvironmentOverride{
        .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId,
        .drawSkybox = false,
    };
}

auto ViewportController::BuildPreviewClearColor() noexcept -> rhi::ClearColor {
    return rhi::ClearColor{0.045F, 0.048F, 0.052F, 1.0F};
}

auto ViewportController::ActiveCamera() noexcept -> ViewportCameraState& {
    return state_.cameras[state_.activeSlot];
}

auto ViewportController::ActiveCamera() const noexcept -> const ViewportCameraState& {
    return state_.cameras[state_.activeSlot];
}

auto ViewportController::Camera(std::size_t slot) noexcept -> ViewportCameraState& {
    return state_.cameras[slot];
}

auto ViewportController::Camera(std::size_t slot) const noexcept -> const ViewportCameraState& {
    return state_.cameras[slot];
}

auto ViewportController::ActiveCameraSize() const noexcept -> const std::optional<ViewportSize>& {
    return views_[state_.activeSlot].lastValidCameraSize;
}

auto ViewportController::ActivePane() const noexcept
    -> const std::optional<ViewportPaneObservation>& {
    return views_[state_.activeSlot].pane;
}

auto ViewportController::Pane(std::size_t slot) const noexcept
    -> const std::optional<ViewportPaneObservation>& {
    return views_[slot].pane;
}

auto ViewportController::MakeRenderSize(float logicalWidth, float logicalHeight, float dpiScale)
    -> Result<ViewportSize> {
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
    return Result<ViewportSize>::Ok(ViewportSize{.width = physicalWidth, .height = physicalHeight});
}

auto ViewportController::BuildCameraView(std::size_t slot, const ViewportSize& renderSize) const
    -> Result<scene::CameraView> {
    return BuildSceneCameraView(Camera(slot), renderSize.width, renderSize.height);
}

void ViewportController::BeginViewportLayoutFrame() noexcept {
    for (auto& view : views_) {
        view.currentFrameRenderSize.reset();
        view.pane.reset();
    }
}

void ViewportController::ClearPaneHover() noexcept {
    for (auto& view : views_)
        view.hovered = false;
}

auto ViewportController::ActivePaneHovered() const noexcept -> bool {
    return views_[state_.activeSlot].hovered;
}

auto ViewportController::ObserveViewportPane(std::size_t slot, platform::WindowId window,
                                             const scene_viewport::PaneGeometry& geometry)
    -> Result<void> {
    if (slot >= ViewCount() || !window.IsValid() || !geometry.visible ||
        !dgui::IsFiniteNonEmptyRect(geometry.imageRect) || !std::isfinite(geometry.dpiScale) ||
        geometry.dpiScale <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor viewport observation requires a window and visible image geometry",
            duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(
        const auto renderSize,
        MakeRenderSize(geometry.imageRect.Width(), geometry.imageRect.Height(), geometry.dpiScale));
    auto& view = views_[slot];
    view.pane = ViewportPaneObservation{
        .window = window,
        .geometry = geometry,
        .renderSize = renderSize,
    };
    view.currentFrameRenderSize = renderSize;
    view.lastValidCameraSize = renderSize;
    view.hovered = geometry.imageHovered || geometry.paneHovered;
    return Result<void>::Ok();
}

auto ViewportController::RenderSize(std::size_t slot, std::uint32_t fallbackWidth,
                                    std::uint32_t fallbackHeight) -> Result<ViewportSize> {
    auto& view = views_[slot];
    ViewportSize target{.width = fallbackWidth, .height = fallbackHeight};
    if (view.currentFrameRenderSize.has_value()) {
        target = *view.currentFrameRenderSize;
    }
    if (target.width == 0 || target.height == 0) {
        return Result<ViewportSize>::Err(
            ErrorCode::InvalidData,
            "Editor viewport render size requires a non-zero observed or fallback size",
            duct::ErrorSubsystem::Editor);
    }

    view.lastValidCameraSize = target;
    return Result<ViewportSize>::Ok(target);
}

auto ViewportController::BuildActiveCameraView() const -> Result<scene::CameraView> {
    if (!ActiveCameraSize().has_value()) {
        return Result<scene::CameraView>::Err(ErrorCode::InvalidData,
                                              "Editor viewport camera size is not available",
                                              duct::ErrorSubsystem::Editor);
    }
    return BuildCameraView(state_.activeSlot, *ActiveCameraSize());
}

auto ViewportController::BuildAnalyticGridOverlayConfig(std::size_t slot,
                                                        const ui_theme::RuntimeStore& theme) const
    -> Result<render_overlays::AnalyticGridConfig> {
    auto config = views_[slot].gridConfig;
    const auto projection = Camera(slot).projection;
    const bool alongX =
        projection == ViewportProjection::Left || projection == ViewportProjection::Right;
    config.plane = projection == ViewportProjection::Front ? render_overlays::GridPlane::XY
                   : alongX                                ? render_overlays::GridPlane::ZY
                                                           : render_overlays::GridPlane::XZ;
    auto minor =
        ResolveThemeColor(theme, ui_theme::ColorRole::GridMinor, "Editor grid minor color");
    if (minor.IsErr()) {
        return Result<render_overlays::AnalyticGridConfig>::Err(std::move(minor).TakeError());
    }
    auto major =
        ResolveThemeColor(theme, ui_theme::ColorRole::GridMajor, "Editor grid major color");
    if (major.IsErr()) {
        return Result<render_overlays::AnalyticGridConfig>::Err(std::move(major).TakeError());
    }
    auto axisX =
        ResolveThemeColor(theme, alongX ? ui_theme::ColorRole::GizmoZ : ui_theme::ColorRole::GizmoX,
                          "Editor grid U axis color");
    if (axisX.IsErr()) {
        return Result<render_overlays::AnalyticGridConfig>::Err(std::move(axisX).TakeError());
    }
    auto axisZ = ResolveThemeColor(theme,
                                   projection == ViewportProjection::Front || alongX
                                       ? ui_theme::ColorRole::GizmoY
                                       : ui_theme::ColorRole::GizmoZ,
                                   "Editor grid V axis color");
    if (axisZ.IsErr()) {
        return Result<render_overlays::AnalyticGridConfig>::Err(std::move(axisZ).TakeError());
    }

    config.minorColor = render_overlays::ToAnalyticGridColor(minor.Unwrap());
    config.majorColor = render_overlays::ToAnalyticGridColor(major.Unwrap());
    config.axisUColor = render_overlays::ToAnalyticGridColor(axisX.Unwrap());
    config.axisVColor = render_overlays::ToAnalyticGridColor(axisZ.Unwrap());
    auto validation = render_overlays::ValidateAnalyticGridConfig(config);
    if (validation.IsErr()) {
        return Result<render_overlays::AnalyticGridConfig>::Err(std::move(validation).TakeError());
    }
    return Result<render_overlays::AnalyticGridConfig>::Ok(config);
}

auto ViewportController::ConstructionPlane(std::size_t slot) const noexcept -> math::Plane {
    const auto projection = Camera(slot).projection;
    const auto normal =
        projection == ViewportProjection::Front ? math::float3{0, 0, 1}
        : projection == ViewportProjection::Left || projection == ViewportProjection::Right
            ? math::float3{1, 0, 0}
            : math::float3{0, 1, 0};
    return {.normal = normal, .distance = -views_[slot].gridConfig.planeOffset};
}

auto ViewportController::BuildSelectionOutlineConfig(const ui_theme::RuntimeStore& theme) const
    -> Result<render_overlays::EditorSelectionOutlineConfig> {
    auto selectionColor = ResolveThemeColor(theme, ui_theme::ColorRole::SelectionOutline,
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

auto ViewportController::PreviewDiagnostic() const noexcept -> const ViewportPreviewDiagnostic& {
    return previewDiagnostic_;
}

} // namespace duct::editor
