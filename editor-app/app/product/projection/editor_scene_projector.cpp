#include "editor-app/app/product/projection/editor_scene_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array kCells{
    EditorSceneViewportCellModel{.stableId = "perspective", .viewLabel = "Perspective"},
    EditorSceneViewportCellModel{.stableId = "top", .viewLabel = "Top"},
    EditorSceneViewportCellModel{.stableId = "front", .viewLabel = "Front"},
    EditorSceneViewportCellModel{.stableId = "side", .viewLabel = "Side"},
};

[[nodiscard]] auto ActiveCellId(EditorSceneViewportView view) noexcept -> std::string_view {
    switch (view) {
    case EditorSceneViewportView::Perspective:
        return kCells[0].stableId;
    case EditorSceneViewportView::Top:
        return kCells[1].stableId;
    case EditorSceneViewportView::Front:
        return kCells[2].stableId;
    case EditorSceneViewportView::Side:
        return kCells[3].stableId;
    }
    return {};
}

[[nodiscard]] auto CameraPositionText(const EditorViewportCameraState& camera) -> std::string {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << "Camera " << camera.position.x << ", "
           << camera.position.y << ", " << camera.position.z;
    return stream.str();
}

[[nodiscard]] auto CameraFovText(const EditorViewportCameraState& camera) -> std::string {
    constexpr float kRadiansToDegrees = 57.29577951308232F;
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << "FOV "
           << camera.verticalFovRadians * kRadiansToDegrees << "°";
    return stream.str();
}

[[nodiscard]] auto IsFiniteCamera(const EditorViewportCameraState& camera) noexcept -> bool {
    return math::IsFinite(camera.position) && std::isfinite(camera.verticalFovRadians) &&
           camera.verticalFovRadians > 0.0F;
}

} // namespace

auto IsValidEditorSceneViewportView(EditorSceneViewportView view) noexcept -> bool {
    switch (view) {
    case EditorSceneViewportView::Perspective:
    case EditorSceneViewportView::Top:
    case EditorSceneViewportView::Front:
    case EditorSceneViewportView::Side:
        return true;
    }
    return false;
}

auto ValidateEditorSceneViewportUiState(const EditorSceneViewportUiState& state) -> Result<void> {
    if (!IsValidEditorSceneViewportLayoutMode(state.layoutMode) ||
        !IsValidEditorSceneViewportView(state.activeView) ||
        (state.layoutMode == EditorSceneViewportLayoutMode::Single &&
         state.activeView != EditorSceneViewportView::Perspective)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor scene viewport UI state requires a valid layout and active view",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto EditorSceneProjection::Project(const EditorSceneProjectorInput& input)
    -> Result<EditorSceneProjection> {
    DUCT_TRY(ValidateEditorSceneViewportUiState(input.uiState));
    if (input.frame.frameSerial == 0 || input.frame.activeToolName.empty() ||
        !IsFiniteCamera(input.frame.viewportCamera)) {
        return Result<EditorSceneProjection>::Err(
            ErrorCode::InvalidData,
            "Editor scene projection requires a live frame, active tool, and valid camera",
            ErrorSubsystem::Editor);
    }

    const bool validTexture = input.texture.state == EditorSceneViewportTextureState::Valid;
    const bool unavailableTexture =
        input.texture.state == EditorSceneViewportTextureState::Unavailable;
    const bool deviceLost =
        input.frame.viewportDiagnostic == EditorViewportPreviewDiagnosticState::DeviceLost;
    const std::string_view unavailableReason = !input.texture.unavailableReason.empty()
                                                   ? input.texture.unavailableReason
                                                   : input.frame.viewportDiagnosticMessage;
    if ((!validTexture && !unavailableTexture) ||
        (validTexture && (!input.texture.texture.IsValid() || deviceLost ||
                          !input.texture.unavailableReason.empty())) ||
        (unavailableTexture && (input.texture.texture.IsValid() || unavailableReason.empty()))) {
        return Result<EditorSceneProjection>::Err(
            ErrorCode::InvalidData,
            "Editor scene projection requires a texture consistent with renderer diagnostics",
            ErrorSubsystem::Editor);
    }

    EditorSceneProjection projection;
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
    auto validModel = ValidateEditorSceneViewportModel(model);
    if (validModel.IsErr()) {
        return Result<EditorSceneProjection>::Err(std::move(validModel).TakeError());
    }
    return Result<EditorSceneProjection>::Ok(std::move(projection));
}

EditorSceneProjection::EditorSceneProjection(EditorSceneProjection&& other) noexcept
    : uiState_(other.uiState_), capabilities_(other.capabilities_), transport_(other.transport_),
      texture_(other.texture_),
      textureUnavailableReason_(std::move(other.textureUnavailableReason_)),
      toolLabel_(std::move(other.toolLabel_)),
      coordinateSummary_(std::move(other.coordinateSummary_)), stats_(std::move(other.stats_)) {
    RebuildViews();
}

auto EditorSceneProjection::operator=(EditorSceneProjection&& other) noexcept
    -> EditorSceneProjection& {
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

void EditorSceneProjection::RebuildViews() noexcept {
    for (std::size_t index = 0; index < stats_.size(); ++index) {
        statViews_[index] = stats_[index];
    }
    texture_.unavailableReason = textureUnavailableReason_;
}

auto EditorSceneProjection::View() const noexcept -> EditorSceneProjectionView {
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
