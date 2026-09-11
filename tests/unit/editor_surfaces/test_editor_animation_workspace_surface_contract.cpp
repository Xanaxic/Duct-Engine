#include "engine/ui/editor_surfaces/editor_animation_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<std::uint32_t, 3> kRootKeys{0, 30, 60};
constexpr std::array<std::uint32_t, 3> kArmKeys{0, 20, 60};
constexpr std::array<animation::TrackModel, 2> kTracks{
    animation::TrackModel{
        .stableId = "root", .label = "Root", .type = "Transform Track", .keyframes = kRootKeys},
    animation::TrackModel{
        .stableId = "arm", .label = "Arm", .type = "Transform Track", .keyframes = kArmKeys},
};

[[nodiscard]] auto ValidModel() -> animation::WorkspaceModel {
    return {.clipName = "AN_Test",
            .rigName = "SK_Test",
            .interpolation = "Auto Bezier",
            .framesPerSecond = 30,
            .firstFrame = 0,
            .lastFrame = 60,
            .currentFrame = 30,
            .selectedTrackId = "root",
            .tracks = kTracks};
}

TEST(EditorAnimationWorkspaceSurfaceContract, AcceptsBorrowedTrackAndKeyData) {
    const auto model = ValidModel();

    EXPECT_TRUE(animation::ValidateWorkspaceModel(model).IsOk());
    EXPECT_TRUE(animation::IsValidWorkspaceView(model.view));
    EXPECT_TRUE(animation::IsValidWorkspaceTool(model.tool));
    EXPECT_TRUE(animation::IsValidTransportState(model.transport));
}

TEST(EditorAnimationWorkspaceSurfaceContract, RejectsBrokenIdentityAndKeyDomains) {
    auto missingSelection = ValidModel();
    missingSelection.selectedTrackId = "missing";
    EXPECT_TRUE(animation::ValidateWorkspaceModel(missingSelection).IsErr());

    auto duplicateTracks = kTracks;
    duplicateTracks[1].stableId = duplicateTracks[0].stableId;
    auto duplicateIdentity = ValidModel();
    duplicateIdentity.tracks = duplicateTracks;
    EXPECT_TRUE(animation::ValidateWorkspaceModel(duplicateIdentity).IsErr());

    constexpr std::array<std::uint32_t, 3> kUnorderedKeys{0, 40, 20};
    auto invalidTracks = kTracks;
    invalidTracks[0].keyframes = kUnorderedKeys;
    auto invalidKeys = ValidModel();
    invalidKeys.tracks = invalidTracks;
    EXPECT_TRUE(animation::ValidateWorkspaceModel(invalidKeys).IsErr());
}

TEST(EditorAnimationWorkspaceSurfaceContract, RejectsInvalidFrameAndTransportDomains) {
    auto frame = ValidModel();
    frame.currentFrame = 61;
    EXPECT_TRUE(animation::ValidateWorkspaceModel(frame).IsErr());

    auto transport = ValidModel();
    transport.transport = static_cast<animation::TransportState>(255);
    EXPECT_TRUE(animation::ValidateWorkspaceModel(transport).IsErr());
}

TEST(EditorAnimationWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const animation::WorkspaceResult result{
        .intents = {
            animation::SetWorkspaceViewIntent{animation::WorkspaceView::CurveEditor},
            animation::SetWorkspaceToolIntent{animation::WorkspaceTool::Curve},
            animation::SelectTrackIntent{.stableId = "arm"},
            animation::SelectKeyIntent{.trackId = "root", .frame = 30},
            animation::RequestTransportIntent{animation::TransportAction::Play},
            animation::SetWorkspaceOptionIntent{
                .option = animation::WorkspaceOption::FrameSnap,
                .enabled = false,
            },
        }};

    ASSERT_EQ(result.intents.size(), 6U);
    EXPECT_TRUE(std::holds_alternative<animation::SetWorkspaceViewIntent>(result.intents[0]));
    const auto& track = std::get<animation::SelectTrackIntent>(result.intents[2]);
    EXPECT_EQ(track.stableId, "arm");
    const auto& key = std::get<animation::SelectKeyIntent>(result.intents[3]);
    EXPECT_EQ(key.trackId, "root");
    EXPECT_EQ(key.frame, 30U);
}

} // namespace
} // namespace duct::editor::test
