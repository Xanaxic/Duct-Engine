#include "editor-app/app/product/projection/editor_scene_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array kCells{
    SceneViewportCellModel{.stableId = "perspective", .viewLabel = "Perspective"},
    SceneViewportCellModel{.stableId = "top", .viewLabel = "Top"},
    SceneViewportCellModel{.stableId = "front", .viewLabel = "Front"},
    SceneViewportCellModel{.stableId = "side", .viewLabel = "Side"},
};

[[nodiscard]] auto ActiveCellId(SceneViewportView view) noexcept -> std::string_view {
    switch (view) {
    case SceneViewportView::Perspective:
        return kCells[0].stableId;
    case SceneViewportView::Top:
        return kCells[1].stableId;
    case SceneViewportView::Front:
        return kCells[2].stableId;
    case SceneViewportView::Side:
        return kCells[3].stableId;
    }
    return {};
}

[[nodiscard]] auto CameraPositionText(const ViewportCameraState& camera) -> std::string {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << "Camera " << camera.position.x << ", "
           << camera.position.y << ", " << camera.position.z;
    return stream.str();
}

[[nodiscard]] auto CameraFovText(const ViewportCameraState& camera) -> std::string {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << "FOV "
           << math::RadiansToDegrees(camera.horizontalFovRadians) << "°";
    return stream.str();
}

[[nodiscard]] auto IsFiniteCamera(const ViewportCameraState& camera) noexcept -> bool {
    return math::IsFinite(camera.position) && std::isfinite(camera.horizontalFovRadians) &&
           camera.horizontalFovRadians > 0.0F;
}

} // namespace

auto IsValidSceneViewportView(SceneViewportView view) noexcept -> bool {
    switch (view) {
    case SceneViewportView::Perspective:
    case SceneViewportView::Top:
    case SceneViewportView::Front:
    case SceneViewportView::Side:
        return true;
    }
    return false;
}

auto ValidateSceneViewportUiState(const SceneViewportUiState& state) -> Result<void> {
    if (!IsValidSceneViewportLayoutMode(state.layoutMode) ||
        !IsValidSceneViewportView(state.activeView) ||
        (state.layoutMode == SceneViewportLayoutMode::Single &&
         state.activeView != SceneViewportView::Perspective)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor scene viewport UI state requires a valid layout and active view",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto SceneProjection::Project(const SceneProjectorInput& input)
    -> Result<SceneProjection> {
    DUCT_TRY(ValidateSceneViewportUiState(input.uiState));
    if (input.frame.frameSerial == 0 || input.frame.activeToolName.empty() ||
        !IsFiniteCamera(input.frame.viewportCamera)) {
        return Result<SceneProjection>::Err(
            ErrorCode::InvalidData,
            "Editor scene projection requires a live frame, active tool, and valid camera",
            ErrorSubsystem::Editor);
    }

    const bool validTexture = input.texture.state == SceneViewportTextureState::Valid;
    const bool unavailableTexture =
        input.texture.state == SceneViewportTextureState::Unavailable;
    const bool deviceLost =
        input.frame.viewportDiagnostic == ViewportPreviewDiagnosticState::DeviceLost;
    const std::string_view unavailableReason = !input.texture.unavailableReason.empty()
                                                   ? input.texture.unavailableReason
                                                   : input.frame.viewportDiagnosticMessage;
    if ((!validTexture && !unavailableTexture) ||
        (validTexture && (!input.texture.texture.IsValid() || deviceLost ||
                          !input.texture.unavailableReason.empty())) ||
        (unavailableTexture && (input.texture.texture.IsValid() || unavailableReason.empty()))) {
        return Result<SceneProjection>::Err(
            ErrorCode::InvalidData,
            "Editor scene projection requires a texture consistent with renderer diagnostics",
            ErrorSubsystem::Editor);
    }

    SceneProjection projection;
    projection.uiState_ = input.uiState;
    projection.capabilities_ = input.capabilities;
    projection.texture_ = input.texture;
    projection.textureUnavailableReason_ = std::string(unavailableReason);
    projection.toolLabel_ = std::string(input.frame.activeToolName);
    projection.coordinateSummary_ = "CAMERA · PERSPECTIVE";
    if (input.frame.viewportSize.has_value()) {
        projection.stats_[0] = std::to_string(input.frame.viewportSize->width) + " × " +
                               std::to_string(input.frame.viewportSize->height);
    } else {
        projection.stats_[0] = "Viewport size pending";
    }
    projection.stats_[1] = CameraPositionText(input.frame.viewportCamera);
    projection.stats_[2] = CameraFovText(input.frame.viewportCamera);
    projection.RebuildViews();

    auto model = projection.View().viewport;
    auto validModel = ValidateSceneViewportModel(model);
    if (validModel.IsErr()) {
        return Result<SceneProjection>::Err(std::move(validModel).TakeError());
    }
    return Result<SceneProjection>::Ok(std::move(projection));
}

SceneProjection::SceneProjection(SceneProjection&& other) noexcept
    : uiState_(other.uiState_), capabilities_(other.capabilities_), transport_(other.transport_),
      texture_(other.texture_),
      textureUnavailableReason_(std::move(other.textureUnavailableReason_)),
      toolLabel_(std::move(other.toolLabel_)),
      coordinateSummary_(std::move(other.coordinateSummary_)), stats_(std::move(other.stats_)) {
    RebuildViews();
}

auto SceneProjection::operator=(SceneProjection&& other) noexcept
    -> SceneProjection& {
    if (this == &other) {
        return *this;
    }
    uiState_ = other.uiState_;
    capabilities_ = other.capabilities_;
    transport_ = other.transport_;
    texture_ = other.texture_;
    textureUnavailableReason_ = std::move(other.textureUnavailableReason_);
    toolLabel_ = std::move(other.toolLabel_);
    coordinateSummary_ = std::move(other.coordinateSummary_);
    stats_ = std::move(other.stats_);
    RebuildViews();
    return *this;
}

void SceneProjection::RebuildViews() noexcept {
    for (std::size_t index = 0; index < stats_.size(); ++index) {
        statViews_[index] = stats_[index];
    }
    texture_.unavailableReason = textureUnavailableReason_;
}

auto SceneProjection::View() const noexcept -> SceneProjectionView {
    return {
        .viewport = {.cells = kCells,
                     .activeCellId = ActiveCellId(uiState_.activeView),
                     .stats = statViews_,
                     .toolLabel = toolLabel_,
                     .coordinateSummary = coordinateSummary_,
                     .layoutMode = uiState_.layoutMode,
                     .transport = transport_,
                     .layoutControlEnabled = capabilities_.layoutControl,
                     .transportControlsEnabled = capabilities_.transportControls},
        .texture = texture_,
    };
}

} // namespace duct::editor
