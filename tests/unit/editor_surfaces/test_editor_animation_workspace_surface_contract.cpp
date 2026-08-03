#include "engine/ui/editor_surfaces/editor_animation_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<std::uint32_t, 3> kRootKeys{0, 30, 60};
constexpr std::array<std::uint32_t, 3> kArmKeys{0, 20, 60};
constexpr std::array<EditorAnimationTrackModel, 2> kTracks{
    EditorAnimationTrackModel{
        .stableId = "root", .label = "Root", .type = "Transform Track", .keyframes = kRootKeys},
    EditorAnimationTrackModel{
        .stableId = "arm", .label = "Arm", .type = "Transform Track", .keyframes = kArmKeys},
};

[[nodiscard]] auto ValidModel() -> EditorAnimationWorkspaceModel {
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

    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(model).IsOk());
    EXPECT_TRUE(IsValidEditorAnimationWorkspaceView(model.view));
    EXPECT_TRUE(IsValidEditorAnimationWorkspaceTool(model.tool));
    EXPECT_TRUE(IsValidEditorAnimationTransportState(model.transport));
}

TEST(EditorAnimationWorkspaceSurfaceContract, RejectsBrokenIdentityAndKeyDomains) {
    auto missingSelection = ValidModel();
    missingSelection.selectedTrackId = "missing";
    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(missingSelection).IsErr());

    auto duplicateTracks = kTracks;
    duplicateTracks[1].stableId = duplicateTracks[0].stableId;
    auto duplicateIdentity = ValidModel();
    duplicateIdentity.tracks = duplicateTracks;
    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(duplicateIdentity).IsErr());

    constexpr std::array<std::uint32_t, 3> kUnorderedKeys{0, 40, 20};
    auto invalidTracks = kTracks;
    invalidTracks[0].keyframes = kUnorderedKeys;
    auto invalidKeys = ValidModel();
    invalidKeys.tracks = invalidTracks;
    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(invalidKeys).IsErr());
}

TEST(EditorAnimationWorkspaceSurfaceContract, RejectsInvalidFrameAndTransportDomains) {
    auto frame = ValidModel();
    frame.currentFrame = 61;
    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(frame).IsErr());

    auto transport = ValidModel();
    transport.transport = static_cast<EditorAnimationTransportState>(255);
    EXPECT_TRUE(ValidateEditorAnimationWorkspaceModel(transport).IsErr());
}

TEST(EditorAnimationWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const EditorAnimationWorkspaceResult result{
        .intents = {
            EditorSetAnimationWorkspaceViewIntent{EditorAnimationWorkspaceView::CurveEditor},
            EditorSetAnimationWorkspaceToolIntent{EditorAnimationWorkspaceTool::Curve},
            EditorSelectAnimationTrackIntent{.stableId = "arm"},
            EditorSelectAnimationKeyIntent{.trackId = "root", .frame = 30},
            EditorRequestAnimationTransportIntent{EditorAnimationTransportAction::Play},
            EditorSetAnimationWorkspaceOptionIntent{
                .option = EditorAnimationWorkspaceOption::FrameSnap,
                .enabled = false,
            },
        }};

    ASSERT_EQ(result.intents.size(), 6U);
    EXPECT_TRUE(std::holds_alternative<EditorSetAnimationWorkspaceViewIntent>(result.intents[0]));
    const auto& track = std::get<EditorSelectAnimationTrackIntent>(result.intents[2]);
    EXPECT_EQ(track.stableId, "arm");
    const auto& key = std::get<EditorSelectAnimationKeyIntent>(result.intents[3]);
    EXPECT_EQ(key.trackId, "root");
    EXPECT_EQ(key.frame, 30U);
}

} // namespace
} // namespace duct::editor::test
