#include "engine/ui/editor_surfaces/editor_profiler_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<profiler::FrameSampleModel, 3> kFrames{
    profiler::FrameSampleModel{.frameId = 100, .normalizedValue = 0.25F},
    profiler::FrameSampleModel{.frameId = 101, .normalizedValue = 0.5F},
    profiler::FrameSampleModel{.frameId = 102, .normalizedValue = 0.75F},
};
constexpr std::array<profiler::LaneBlockModel, 2> kBlocks{
    profiler::LaneBlockModel{.normalizedStart = 0.1F, .normalizedWidth = 0.2F},
    profiler::LaneBlockModel{.normalizedStart = 0.5F, .normalizedWidth = 0.25F},
};
constexpr std::array<profiler::LaneModel, 1> kLanes{
    profiler::LaneModel{.stableId = "main", .label = "Main Thread", .blocks = kBlocks},
};
constexpr std::array<profiler::MetricRowModel, 1> kHotspots{
    profiler::MetricRowModel{.stableId = "hotspot", .label = "EditorFrame", .value = "2 ms"},
};
constexpr std::array<profiler::MetricRowModel, 1> kTotals{
    profiler::MetricRowModel{.stableId = "total", .label = "Frame", .value = "6 ms"},
};
constexpr std::array<std::string_view, 1> kBudgets{"Frame · 6 ms"};

[[nodiscard]] auto ValidModel() -> profiler::WorkspaceModel {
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

    EXPECT_TRUE(profiler::ValidateWorkspaceModel(model).IsOk());
    EXPECT_TRUE(profiler::IsValidDomain(model.domain));
    EXPECT_TRUE(profiler::IsValidWorkspaceTool(model.tool));
    EXPECT_TRUE(profiler::IsValidCaptureState(model.captureState));
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsMissingSelectedFrame) {
    auto model = ValidModel();
    model.selectedFrameId = 999;

    EXPECT_TRUE(profiler::ValidateWorkspaceModel(model).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsUnorderedOrUnnormalizedSamples) {
    auto unordered = kFrames;
    unordered[2].frameId = 101;
    auto unorderedModel = ValidModel();
    unorderedModel.frames = unordered;
    EXPECT_TRUE(profiler::ValidateWorkspaceModel(unorderedModel).IsErr());

    auto unnormalized = kFrames;
    unnormalized[1].normalizedValue = 1.1F;
    auto unnormalizedModel = ValidModel();
    unnormalizedModel.frames = unnormalized;
    EXPECT_TRUE(profiler::ValidateWorkspaceModel(unnormalizedModel).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, RejectsLaneBlocksOutsideNormalizedDomain) {
    auto blocks = kBlocks;
    blocks[1] = {.normalizedStart = 0.9F, .normalizedWidth = 0.2F};
    auto lanes = kLanes;
    lanes[0].blocks = blocks;
    auto model = ValidModel();
    model.lanes = lanes;

    EXPECT_TRUE(profiler::ValidateWorkspaceModel(model).IsErr());
}

TEST(EditorProfilerWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const profiler::WorkspaceResult result{
        .intents = {
            profiler::SetDomainIntent{profiler::Domain::Gpu},
            profiler::SetWorkspaceToolIntent{profiler::WorkspaceTool::DrawCalls},
            profiler::RequestCaptureIntent{profiler::CaptureAction::Start},
            profiler::SelectFrameIntent{.frameId = 102},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<profiler::SetDomainIntent>(result.intents[0]));
    EXPECT_EQ(std::get<profiler::SetWorkspaceToolIntent>(result.intents[1]).tool,
              profiler::WorkspaceTool::DrawCalls);
    EXPECT_EQ(std::get<profiler::SelectFrameIntent>(result.intents[3]).frameId, 102U);
}

} // namespace
} // namespace duct::editor::test
