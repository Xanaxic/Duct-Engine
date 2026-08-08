#include "editor_pane_service_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <utility>

namespace duct::editor {

namespace {

constexpr std::string_view kConsoleReason =
    "Command console service is not implemented on the product path.";
constexpr std::string_view kMaterialReason =
    "Material document and graph services are not implemented on the product path.";
constexpr std::string_view kAnimationReason =
    "Animation clip and timeline services are not implemented on the product path.";
constexpr std::string_view kProfilerReason =
    "Profiler capture and sample-query services are not implemented on the product path.";

[[nodiscard]] auto Ready() noexcept -> EditorSurfaceAvailability {
    return {.state = EditorSurfaceAvailabilityState::Ready};
}
[[nodiscard]] auto Unavailable(std::string_view reason) noexcept -> EditorSurfaceAvailability {
    return {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason};
}

} // namespace

auto EditorPaneServiceProjection::Project(const EditorPaneServiceProjectorInput& input)
    -> Result<EditorPaneServiceProjection> {
    if ((!input.assetBrowserReady && input.assetBrowserUnavailableReason.empty()) ||
        (input.assetBrowserReady && !input.assetBrowserUnavailableReason.empty()) ||
        (!input.outputLogReady && input.outputLogUnavailableReason.empty()) ||
        (input.outputLogReady && !input.outputLogUnavailableReason.empty())) {
        return Result<EditorPaneServiceProjection>::Err(
            ErrorCode::InvalidData,
            "Editor pane service availability requires a reason exactly when unavailable",
            ErrorSubsystem::Editor);
    }
    EditorPaneServiceProjection projection;
    projection.assetBrowserReady_ = input.assetBrowserReady;
    projection.assetBrowserUnavailableReason_ = input.assetBrowserUnavailableReason;
    projection.outputLogReady_ = input.outputLogReady;
    projection.outputLogUnavailableReason_ = input.outputLogUnavailableReason;
    return Result<EditorPaneServiceProjection>::Ok(std::move(projection));
}

auto EditorPaneServiceProjection::SurfaceAvailability(EditorWorkspaceKind workspace,
                                                      EditorPaneKind pane) const
    -> Result<EditorSurfaceAvailability> {
    if (workspace < EditorWorkspaceKind::Scene || workspace > EditorWorkspaceKind::Profiler ||
        pane < EditorPaneKind::Toolbox || pane > EditorPaneKind::FrameInspector) {
        return Result<EditorSurfaceAvailability>::Err(
            ErrorCode::InvalidData, "Editor pane service request is outside the catalog domain",
            ErrorSubsystem::Editor);
    }
    switch (workspace) {
    case EditorWorkspaceKind::Scene:
        switch (pane) {
        case EditorPaneKind::AssetBrowser:
            return Result<EditorSurfaceAvailability>::Ok(
                assetBrowserReady_ ? Ready() : Unavailable(assetBrowserUnavailableReason_));
        case EditorPaneKind::Console:
            return Result<EditorSurfaceAvailability>::Ok(Unavailable(kConsoleReason));
        case EditorPaneKind::OutputLog:
            return Result<EditorSurfaceAvailability>::Ok(
                outputLogReady_ ? Ready() : Unavailable(outputLogUnavailableReason_));
        case EditorPaneKind::Toolbox:
        case EditorPaneKind::SceneViewport:
        case EditorPaneKind::Hierarchy:
        case EditorPaneKind::Inspector:
            return Result<EditorSurfaceAvailability>::Ok(Ready());
        default:
            break;
        }
        break;
    case EditorWorkspaceKind::Materials:
        switch (pane) {
        case EditorPaneKind::Toolbox:
        case EditorPaneKind::MaterialGraph:
        case EditorPaneKind::MaterialPreview:
        case EditorPaneKind::MaterialParameters:
        case EditorPaneKind::MaterialNodeInspector:
        case EditorPaneKind::MaterialAssetPicker:
            return Result<EditorSurfaceAvailability>::Ok(Unavailable(kMaterialReason));
        default:
            break;
        }
        break;
    case EditorWorkspaceKind::Animation:
        switch (pane) {
        case EditorPaneKind::Toolbox:
        case EditorPaneKind::RigPreview:
        case EditorPaneKind::TrackList:
        case EditorPaneKind::Timeline:
        case EditorPaneKind::CurveEditor:
        case EditorPaneKind::KeyInspector:
            return Result<EditorSurfaceAvailability>::Ok(Unavailable(kAnimationReason));
        default:
            break;
        }
        break;
    case EditorWorkspaceKind::Profiler:
        switch (pane) {
        case EditorPaneKind::Toolbox:
        case EditorPaneKind::FrameGraph:
        case EditorPaneKind::ThreadTimeline:
        case EditorPaneKind::Hotspots:
        case EditorPaneKind::FrameInspector:
            return Result<EditorSurfaceAvailability>::Ok(Unavailable(kProfilerReason));
        default:
            break;
        }
        break;
    }
    return Result<EditorSurfaceAvailability>::Err(
        ErrorCode::InvalidState, "Editor pane is not part of the requested workspace",
        ErrorSubsystem::Editor);
}

auto EditorPaneServiceProjection::FrameInput(EditorUiKey uiKey, EditorPaneInstanceId instance,
                                             EditorWorkspaceKind workspace,
                                             EditorPaneKind pane) const
    -> Result<EditorProductPaneFrameInput> {
    if (!uiKey.IsValid() || !instance.IsValid()) {
        return Result<EditorProductPaneFrameInput>::Err(
            ErrorCode::InvalidData, "Editor pane frame input requires stable identity",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const auto surface, SurfaceAvailability(workspace, pane));
    return Result<EditorProductPaneFrameInput>::Ok(
        {.uiKey = uiKey,
         .pane = instance,
         .kind = pane,
         .availability = surface.state == EditorSurfaceAvailabilityState::Ready
                             ? EditorProductPaneAvailability::Ready
                             : EditorProductPaneAvailability::Unavailable,
         .unavailableReason = surface.reason});
}

} // namespace duct::editor
