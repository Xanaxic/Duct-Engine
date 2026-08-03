#include "engine/ui/editor_surfaces/editor_profiler_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<EditorProfilerFrameSampleModel, 3> kFrames{
    EditorProfilerFrameSampleModel{.frameId = 100, .normalizedValue = 0.25F},
    EditorProfilerFrameSampleModel{.frameId = 101, .normalizedValue = 0.5F},
    EditorProfilerFrameSampleModel{.frameId = 102, .normalizedValue = 0.75F},
};
constexpr std::array<EditorProfilerLaneBlockModel, 2> kBlocks{
    EditorProfilerLaneBlockModel{.normalizedStart = 0.1F, .normalizedWidth = 0.2F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.5F, .normalizedWidth = 0.25F},
};
constexpr std::array<EditorProfilerLaneModel, 1> kLanes{
    EditorProfilerLaneModel{.stableId = "main", .label = "Main Thread", .blocks = kBlocks},
};
constexpr std::array<EditorProfilerMetricRowModel, 1> kHotspots{
    EditorProfilerMetricRowModel{.stableId = "hotspot", .label = "EditorFrame", .value = "2 ms"},
};
constexpr std::array<EditorProfilerMetricRowModel, 1> kTotals{
    EditorProfilerMetricRowModel{.stableId = "total", .label = "Frame", .value = "6 ms"},
};
constexpr std::array<std::string_view, 1> kBudgets{"Frame · 6 ms"};

[[nodiscard]] auto ValidModel() -> EditorProfilerWorkspaceModel {
    return {.selectedFrameId = 101,
            .target = "Editor",
            .captureWindow = "Latest 5 sec",
            .filterHint = "Filter markers...",
            .liveStatus = "LIVE · 144 Hz",
            .capturedStatus = "CAPTURED · 5 sec",
            .toolbarBudget = "FRAME BUDGET · 6 / 16 ms",
            .graphTitle = "CPU FRAME TIME",
            .graphBudget = "16 ms",
            .sessionBudgets = kBudgets,
            .frames = kFrames,
            .lanes = kLanes,
            .hotspots = kHotspots,
            .frameTotals = kTotals};
}

TEST(EditorProfilerWorkspaceSurfaceContract, AcceptsCompleteBorrowedProfilerData) {
    const auto model = ValidModel();

    EXPECT_TRUE(ValidateEditorProfilerWorkspaceModel(model).IsOk());
    EXPECT_TRUE(IsValidEditorProfilerDomain(model.domain));
    EXPECT_TRUE(IsValidEditorProfilerWorkspaceTool(model.tool));
    EXPECT_TRUE(IsValidEditorProfilerCaptureState(model.captureState));
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsMissingSelectedFrame) {
    auto model = ValidModel();
    model.selectedFrameId = 999;

    EXPECT_TRUE(ValidateEditorProfilerWorkspaceModel(model).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsUnorderedOrUnnormalizedSamples) {
    auto unordered = kFrames;
    unordered[2].frameId = 101;
    auto unorderedModel = ValidModel();
    unorderedModel.frames = unordered;
    EXPECT_TRUE(ValidateEditorProfilerWorkspaceModel(unorderedModel).IsErr());

    auto unnormalized = kFrames;
    unnormalized[1].normalizedValue = 1.1F;
    auto unnormalizedModel = ValidModel();
    unnormalizedModel.frames = unnormalized;
    EXPECT_TRUE(ValidateEditorProfilerWorkspaceModel(unnormalizedModel).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsLaneBlocksOutsideNormalizedDomain) {
    auto blocks = kBlocks;
    blocks[1] = {.normalizedStart = 0.9F, .normalizedWidth = 0.2F};
    auto lanes = kLanes;
    lanes[0].blocks = blocks;
    auto model = ValidModel();
    model.lanes = lanes;

    EXPECT_TRUE(ValidateEditorProfilerWorkspaceModel(model).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const EditorProfilerWorkspaceResult result{
        .intents = {
            EditorSetProfilerDomainIntent{EditorProfilerDomain::Gpu},
            EditorSetProfilerWorkspaceToolIntent{EditorProfilerWorkspaceTool::DrawCalls},
            EditorRequestProfilerCaptureIntent{EditorProfilerCaptureAction::Start},
            EditorSelectProfilerFrameIntent{.frameId = 102},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<EditorSetProfilerDomainIntent>(result.intents[0]));
    EXPECT_EQ(std::get<EditorSetProfilerWorkspaceToolIntent>(result.intents[1]).tool,
              EditorProfilerWorkspaceTool::DrawCalls);
    EXPECT_EQ(std::get<EditorSelectProfilerFrameIntent>(result.intents[3]).frameId, 102U);
}

} // namespace
} // namespace duct::editor::test
