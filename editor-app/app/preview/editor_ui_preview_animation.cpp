#include "editor_ui_preview_animation.h"

#include "editor_ui_preview_session.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array<std::uint32_t, 5> kRootMotionKeys{0, 30, 60, 90, 120};
constexpr std::array<std::uint32_t, 5> kPelvisKeys{0, 24, 48, 72, 120};
constexpr std::array<std::uint32_t, 5> kSpineKeys{0, 36, 60, 84, 120};
constexpr std::array<std::uint32_t, 5> kArmKeys{0, 18, 48, 78, 120};
constexpr std::array<std::uint32_t, 5> kHandleKeys{0, 42, 48, 66, 120};

constexpr std::array<EditorAnimationTrackModel, 5> kTracks{
    EditorAnimationTrackModel{.stableId = "preview.animation.track.root-motion",
                              .label = "Root Motion",
                              .type = "Transform Track",
                              .keyframes = kRootMotionKeys},
    EditorAnimationTrackModel{.stableId = "preview.animation.track.pelvis",
                              .label = "Pelvis",
                              .type = "Transform Track",
                              .keyframes = kPelvisKeys},
    EditorAnimationTrackModel{.stableId = "preview.animation.track.spine",
                              .label = "Spine",
                              .type = "Transform Track",
                              .keyframes = kSpineKeys},
    EditorAnimationTrackModel{.stableId = "preview.animation.track.arm-r",
                              .label = "Arm_R",
                              .type = "Transform Track",
                              .keyframes = kArmKeys},
    EditorAnimationTrackModel{.stableId = "preview.animation.track.tank-handle",
                              .label = "Tank_Handle",
                              .type = "Transform Track",
                              .keyframes = kHandleKeys},
};

[[nodiscard]] auto TrackIndex(std::string_view stableId) noexcept -> std::size_t {
    const auto found = std::ranges::find(kTracks, stableId, &EditorAnimationTrackModel::stableId);
    return found == kTracks.end() ? kTracks.size()
                                  : static_cast<std::size_t>(std::distance(kTracks.begin(), found));
}

[[nodiscard]] auto ToSurfaceTransport(EditorUiPreviewTransportState state)
    -> Result<EditorAnimationTransportState> {
    switch (state) {
    case EditorUiPreviewTransportState::Stopped:
        return Result<EditorAnimationTransportState>::Ok(EditorAnimationTransportState::Stopped);
    case EditorUiPreviewTransportState::Playing:
        return Result<EditorAnimationTransportState>::Ok(EditorAnimationTransportState::Playing);
    case EditorUiPreviewTransportState::Paused:
        return Result<EditorAnimationTransportState>::Ok(EditorAnimationTransportState::Paused);
    }
    return Result<EditorAnimationTransportState>::Err(
        ErrorCode::InvalidState, "Editor preview animation transport is outside its domain",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidatePreviewAnimationState(const EditorUiPreviewWorkspaceState& state)
    -> Result<void> {
    if (state.animationView > static_cast<std::size_t>(EditorAnimationWorkspaceView::CurveEditor) ||
        state.animationTool >= kEditorAnimationWorkspaceToolCount ||
        state.animationTrack >= kTracks.size() || state.animationFrame > 120) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor preview animation state is outside its supported domain",
                                 ErrorSubsystem::Editor);
    }
    auto transport = ToSurfaceTransport(state.transport);
    if (transport.IsErr()) {
        return Result<void>::Err(std::move(transport).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto TrackHasKey(const EditorAnimationTrackModel& track, std::uint32_t frame) noexcept
    -> bool {
    return std::ranges::find(track.keyframes, frame) != track.keyframes.end();
}

} // namespace

auto BuildEditorUiPreviewAnimationWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorAnimationWorkspaceModel> {
    auto stateValid = ValidatePreviewAnimationState(state);
    if (stateValid.IsErr()) {
        return Result<EditorAnimationWorkspaceModel>::Err(std::move(stateValid).TakeError());
    }
    auto transport = ToSurfaceTransport(state.transport);
    if (transport.IsErr()) {
        return Result<EditorAnimationWorkspaceModel>::Err(std::move(transport).TakeError());
    }
    EditorAnimationWorkspaceModel model{
        .clipName = "AN_Foundry_Idle",
        .rigName = "SK_Worker",
        .interpolation = "Auto Bezier",
        .view = static_cast<EditorAnimationWorkspaceView>(state.animationView),
        .tool = static_cast<EditorAnimationWorkspaceTool>(state.animationTool),
        .transport = transport.Unwrap(),
        .framesPerSecond = 30,
        .firstFrame = 0,
        .lastFrame = 120,
        .currentFrame = static_cast<std::uint32_t>(state.animationFrame),
        .selectedTrackId = kTracks[state.animationTrack].stableId,
        .tracks = kTracks,
        .autoKey = state.animationAutoKey,
        .frameSnap = state.animationSnap,
    };
    auto valid = ValidateEditorAnimationWorkspaceModel(model);
    if (valid.IsErr()) {
        return Result<EditorAnimationWorkspaceModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorAnimationWorkspaceModel>::Ok(model);
}

auto ApplyEditorUiPreviewAnimationWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                                  const EditorAnimationWorkspaceResult& result)
    -> Result<void> {
    auto next = state;
    for (const EditorAnimationWorkspaceIntent& intent : result.intents) {
        if (const auto* view = std::get_if<EditorSetAnimationWorkspaceViewIntent>(&intent)) {
            if (!IsValidEditorAnimationWorkspaceView(view->view)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an invalid view intent",
                                         ErrorSubsystem::Editor);
            }
            next.animationView = static_cast<std::size_t>(view->view);
        } else if (const auto* tool = std::get_if<EditorSetAnimationWorkspaceToolIntent>(&intent)) {
            if (!IsValidEditorAnimationWorkspaceTool(tool->tool)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an invalid tool intent",
                                         ErrorSubsystem::Editor);
            }
            next.animationTool = static_cast<std::size_t>(tool->tool);
        } else if (const auto* track = std::get_if<EditorSelectAnimationTrackIntent>(&intent)) {
            const std::size_t index = TrackIndex(track->stableId);
            if (index == kTracks.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an unknown track intent",
                                         ErrorSubsystem::Editor);
            }
            next.animationTrack = index;
        } else if (const auto* key = std::get_if<EditorSelectAnimationKeyIntent>(&intent)) {
            const std::size_t index = TrackIndex(key->trackId);
            if (index == kTracks.size() || !TrackHasKey(kTracks[index], key->frame)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an unknown key intent",
                                         ErrorSubsystem::Editor);
            }
            next.animationTrack = index;
            next.animationFrame = key->frame;
        } else if (const auto* transport =
                       std::get_if<EditorRequestAnimationTransportIntent>(&intent)) {
            switch (transport->action) {
            case EditorAnimationTransportAction::Play:
                next.transport = EditorUiPreviewTransportState::Playing;
                break;
            case EditorAnimationTransportAction::Pause:
                if (next.transport == EditorUiPreviewTransportState::Stopped) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Animation workspace cannot pause a stopped transport",
                                             ErrorSubsystem::Editor);
                }
                next.transport = EditorUiPreviewTransportState::Paused;
                break;
            case EditorAnimationTransportAction::Stop:
                next.transport = EditorUiPreviewTransportState::Stopped;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an invalid transport intent",
                                         ErrorSubsystem::Editor);
            }
        } else if (const auto* option =
                       std::get_if<EditorSetAnimationWorkspaceOptionIntent>(&intent)) {
            switch (option->option) {
            case EditorAnimationWorkspaceOption::AutoKey:
                next.animationAutoKey = option->enabled;
                break;
            case EditorAnimationWorkspaceOption::FrameSnap:
                next.animationSnap = option->enabled;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Animation workspace returned an invalid option intent",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    auto valid = ValidatePreviewAnimationState(next);
    if (valid.IsErr()) {
        return valid;
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
