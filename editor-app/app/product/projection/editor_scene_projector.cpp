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
    scene_viewport::CellModel{.stableId = "0", .viewLabel = "Perspective"},
    scene_viewport::CellModel{.stableId = "1", .viewLabel = "Top"},
    scene_viewport::CellModel{.stableId = "2", .viewLabel = "Front"},
    scene_viewport::CellModel{.stableId = "3", .viewLabel = "Right"},
};

[[nodiscard]] auto ProjectionLabel(ViewportProjection projection) noexcept -> std::string_view {
    switch (projection) {
    case ViewportProjection::Perspective:
        return "Perspective";
    case ViewportProjection::Top:
        return "Top";
    case ViewportProjection::Front:
        return "Front";
    case ViewportProjection::Left:
        return "Left";
    case ViewportProjection::Right:
        return "Right";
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
    if (camera.projection != ViewportProjection::Perspective) {
        stream << std::fixed << std::setprecision(1) << "Height " << camera.orthographicHeight;
        return stream.str();
    }
    stream << std::fixed << std::setprecision(1) << "FOV "
           << math::RadiansToDegrees(camera.horizontalFovRadians) << "°";
    return stream.str();
}

[[nodiscard]] auto IsFiniteCamera(const ViewportCameraState& camera) noexcept -> bool {
    return math::IsFinite(camera.position) && std::isfinite(camera.horizontalFovRadians) &&
           camera.horizontalFovRadians > 0.0F;
}

} // namespace

auto SceneProjection::Project(const SceneProjectorInput& input) -> Result<SceneProjection> {
    DUCT_TRY(ValidateViewportWorkspaceState(input.uiState));
    if (input.frame.frameSerial == 0 || input.frame.activeToolName.empty() ||
        !IsFiniteCamera(input.frame.viewportCamera)) {
        return Result<SceneProjection>::Err(
            ErrorCode::InvalidData,
            "Editor scene projection requires a live frame, active tool, and valid camera",
            ErrorSubsystem::Editor);
    }

    SceneProjection projection;
    const auto count = scene_viewport::VisibleCellCount(input.uiState.layoutMode);
    for (std::size_t slot = 0; slot < count; ++slot) {
        const auto& texture = input.textures[slot];
        const bool validTexture = texture.state == scene_viewport::TextureState::Valid;
        const bool unavailableTexture = texture.state == scene_viewport::TextureState::Unavailable;
        const bool deviceLost =
            input.frame.viewportDiagnostic == ViewportPreviewDiagnosticState::DeviceLost;
        const std::string_view unavailableReason = !texture.unavailableReason.empty()
                                                       ? texture.unavailableReason
                                                       : input.frame.viewportDiagnosticMessage;
        if ((!validTexture && !unavailableTexture) ||
            (validTexture &&
             (!texture.texture.IsValid() || deviceLost || !texture.unavailableReason.empty())) ||
            (unavailableTexture && (texture.texture.IsValid() || unavailableReason.empty()))) {
            return Result<SceneProjection>::Err(
                ErrorCode::InvalidData,
                "Editor scene projection requires a texture consistent with renderer diagnostics",
                ErrorSubsystem::Editor);
        }
        projection.textures_[slot] = texture;
        projection.textureUnavailableReasons_[slot] = std::string(unavailableReason);
    }
    projection.uiState_ = input.uiState;
    projection.capabilities_ = input.capabilities;
    projection.indirectLightingViews_ = input.indirectLightingViews;
    projection.toolLabel_ = std::string(input.frame.activeToolName);
    projection.coordinateSummary_ =
        "CAMERA · " +
        std::string(ProjectionLabel(input.uiState.cameras[input.uiState.activeSlot].projection));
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
    DUCT_TRY(scene_viewport::ValidateModel(model));
    return Result<SceneProjection>::Ok(std::move(projection));
}

SceneProjection::SceneProjection(SceneProjection&& other) noexcept
    : uiState_(other.uiState_), capabilities_(other.capabilities_),
      indirectLightingViews_(other.indirectLightingViews_), textures_(other.textures_),
      textureUnavailableReasons_(std::move(other.textureUnavailableReasons_)),
      toolLabel_(std::move(other.toolLabel_)),
      coordinateSummary_(std::move(other.coordinateSummary_)), stats_(std::move(other.stats_)) {
    RebuildViews();
}

auto SceneProjection::operator=(SceneProjection&& other) noexcept -> SceneProjection& {
    if (this == &other) {
        return *this;
    }
    uiState_ = other.uiState_;
    capabilities_ = other.capabilities_;
    indirectLightingViews_ = other.indirectLightingViews_;
    textures_ = other.textures_;
    textureUnavailableReasons_ = std::move(other.textureUnavailableReasons_);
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
    cells_ = kCells;
    for (std::size_t slot = 0; slot < cells_.size(); ++slot) {
        cells_[slot].viewLabel = ProjectionLabel(uiState_.cameras[slot].projection);
        cells_[slot].renderMode = uiState_.renderModes[slot] == ViewportRenderMode::Wireframe &&
                                          capabilities_.wireframeShading
                                      ? scene_viewport::RenderMode::Wireframe
                                      : scene_viewport::RenderMode::Lit;
        switch (indirectLightingViews_[slot]) {
        case render::IndirectLightingView::Normal:
            break;
        case render::IndirectLightingView::IndirectOff:
            cells_[slot].renderMode = scene_viewport::RenderMode::IndirectOff;
            break;
        case render::IndirectLightingView::IndirectOnly:
            cells_[slot].renderMode = scene_viewport::RenderMode::IndirectOnly;
            break;
        case render::IndirectLightingView::AOOnly:
            cells_[slot].renderMode = scene_viewport::RenderMode::AOOnly;
            break;
        }
        textures_[slot].unavailableReason = textureUnavailableReasons_[slot];
    }
}

auto SceneProjection::View() const noexcept -> SceneProjectionView {
    return {
        .viewport = {.cells = cells_,
                     .activeCellId = cells_[uiState_.activeSlot].stableId,
                     .stats = statViews_,
                     .toolLabel = toolLabel_,
                     .coordinateSummary = coordinateSummary_,
                     .layoutMode = uiState_.layoutMode,
                     .layoutControlEnabled = capabilities_.layoutControl,
                     .splitLayoutControlEnabled = capabilities_.splitLayoutControl,
                     .wireframeAvailable = capabilities_.wireframeShading},
        .textures = {textures_.data(), scene_viewport::VisibleCellCount(uiState_.layoutMode)},
    };
}

} // namespace duct::editor
