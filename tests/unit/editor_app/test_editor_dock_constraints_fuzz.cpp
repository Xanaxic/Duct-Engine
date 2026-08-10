#include "editor-app/app/workspace/editor_workspace_constraints.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"

#include "engine/ui/dgui/dgui_dock_constraints.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;

constexpr std::size_t kFuzzIterationCount = 4096;
constexpr float kGeometryEpsilon = 0.5F;
constexpr float kDockingSeparatorSize = 0.0F;

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto DockHost() -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{21};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{1000 + value};
}

auto MakePane(std::uint64_t value, EditorPaneKind kind, EditorWorkspaceKind workspaceKind)
    -> EditorPaneInstanceState {
    return {
        .id = Pane(value),
        .kind = kind,
        .workspaceKind = workspaceKind,
        .workspace = Workspace(static_cast<std::uint64_t>(workspaceKind) + 1),
        .dockPane = DockPane(value),
        .windowHost = Window(11),
        .dockHost = DockHost(),
        .open = true,
    };
}

auto MakeWorkspacePanes(EditorWorkspaceKind kind) -> std::vector<EditorPaneInstanceState> {
    switch (kind) {
    case EditorWorkspaceKind::Scene:
        return {
            MakePane(1, EditorPaneKind::Toolbox, kind),
            MakePane(2, EditorPaneKind::SceneViewport, kind),
            MakePane(3, EditorPaneKind::Hierarchy, kind),
            MakePane(4, EditorPaneKind::Inspector, kind),
            MakePane(5, EditorPaneKind::AssetBrowser, kind),
            MakePane(6, EditorPaneKind::Console, kind),
            MakePane(7, EditorPaneKind::OutputLog, kind),
        };
    case EditorWorkspaceKind::Materials:
        return {
            MakePane(11, EditorPaneKind::Toolbox, kind),
            MakePane(12, EditorPaneKind::MaterialGraph, kind),
            MakePane(13, EditorPaneKind::MaterialPreview, kind),
            MakePane(14, EditorPaneKind::MaterialParameters, kind),
            MakePane(15, EditorPaneKind::MaterialNodeInspector, kind),
            MakePane(16, EditorPaneKind::MaterialAssetPicker, kind),
        };
    case EditorWorkspaceKind::Animation:
        return {
            MakePane(21, EditorPaneKind::Toolbox, kind),
            MakePane(22, EditorPaneKind::RigPreview, kind),
            MakePane(23, EditorPaneKind::TrackList, kind),
            MakePane(24, EditorPaneKind::Timeline, kind),
            MakePane(25, EditorPaneKind::CurveEditor, kind),
            MakePane(26, EditorPaneKind::KeyInspector, kind),
        };
    case EditorWorkspaceKind::Profiler:
        return {
            MakePane(31, EditorPaneKind::Toolbox, kind),
            MakePane(32, EditorPaneKind::FrameGraph, kind),
            MakePane(33, EditorPaneKind::ThreadTimeline, kind),
            MakePane(34, EditorPaneKind::Hotspots, kind),
            MakePane(35, EditorPaneKind::FrameInspector, kind),
        };
    }
    return {};
}

enum class FuzzAction : std::uint8_t {
    ResizeHost,
    DragSplitter,
    ToggleWorkTray,
    SwitchWorkspace,
};

struct FuzzEvent {
    FuzzAction action = FuzzAction::ResizeHost;
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};

class FixedRandom final {
  public:
    explicit FixedRandom(std::uint32_t seed) : state_(seed) {}

    [[nodiscard]] auto Next() noexcept -> std::uint32_t {
        state_ ^= state_ << 13U;
        state_ ^= state_ >> 17U;
        state_ ^= state_ << 5U;
        return state_;
    }

  private:
    std::uint32_t state_;
};

auto MakeEvents() -> std::vector<FuzzEvent> {
    FixedRandom random{0xD0C3F00DU};
    std::vector<FuzzEvent> events;
    events.reserve(kFuzzIterationCount);
    for (std::size_t index = 0; index < kFuzzIterationCount; ++index) {
        events.push_back({
            .action = static_cast<FuzzAction>(random.Next() % 4U),
            .first = random.Next(),
            .second = random.Next(),
        });
    }
    return events;
}

struct WorkspaceModel {
    EditorWorkspaceKind kind = EditorWorkspaceKind::Scene;
    std::vector<EditorPaneInstanceState> panes;
    duct::dgui::DguiDockTopologySnapshot topology;
};

auto MakeWorkspaceModels(const EditorPaneCatalog& catalog)
    -> duct::Result<std::array<WorkspaceModel, 4>> {
    std::array<WorkspaceModel, 4> models;
    for (std::size_t index = 0; index < models.size(); ++index) {
        auto& model = models[index];
        model.kind = static_cast<EditorWorkspaceKind>(index);
        model.panes = MakeWorkspacePanes(model.kind);
        auto topology =
            BuildEditorWorkspacePreset(catalog, {.workspaceKind = model.kind,
                                                 .dockHost = DockHost(),
                                                 .hostExtent = {.x = 2560.0F, .y = 1200.0F},
                                                 .panes = model.panes});
        if (topology.IsErr()) {
            return duct::Result<std::array<WorkspaceModel, 4>>::Err(
                std::move(topology).TakeError());
        }
        model.topology = std::move(topology).Unwrap();
    }
    return duct::Result<std::array<WorkspaceModel, 4>>::Ok(std::move(models));
}

[[nodiscard]] auto FindNode(duct::dgui::DguiDockTopologySnapshot& topology,
                            duct::dgui::DguiDockSemanticNodeId id)
    -> duct::dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &duct::dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindConstraint(std::span<const duct::dgui::DguiDockSplitConstraint> constraints,
                                  duct::dgui::DguiDockSemanticNodeId id)
    -> const duct::dgui::DguiDockSplitConstraint* {
    const auto found =
        std::ranges::find(constraints, id, &duct::dgui::DguiDockSplitConstraint::node);
    return found == constraints.end() ? nullptr : &*found;
}

void RecordFloat(std::vector<std::uint32_t>& output, float value) {
    output.push_back(std::bit_cast<std::uint32_t>(value));
}

struct SolveContext {
    duct::dgui::DguiDockTopologySnapshot& topology;
    std::span<const duct::dgui::DguiDockSplitConstraint> constraints;
    std::vector<std::uint32_t>& bits;
    bool assertInvariants = false;
    bool valid = true;
};

void SolveNode(SolveContext& context, duct::dgui::DguiDockSemanticNodeId nodeId,
               duct::dgui::DguiRect rect) {
    auto* node = FindNode(context.topology, nodeId);
    if (node == nullptr) {
        ADD_FAILURE() << "Fuzz layout referenced a missing semantic node";
        context.valid = false;
        return;
    }
    node->rect = rect;
    RecordFloat(context.bits, rect.Width());
    RecordFloat(context.bits, rect.Height());

    const auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&node->content);
    if (split == nullptr) {
        return;
    }
    const auto* constraint = FindConstraint(context.constraints, nodeId);
    if (constraint == nullptr) {
        ADD_FAILURE() << "Fuzz layout found a split without semantic constraints";
        context.valid = false;
        return;
    }

    const float nodeExtent =
        split->axis == duct::dgui::DguiDockSplitAxis::Horizontal ? rect.Width() : rect.Height();
    const float available = std::max(0.0F, nodeExtent - kDockingSeparatorSize);
    auto resolved =
        duct::dgui::ResolveDguiDockSplitExtents(available, constraint->first, constraint->second);
    if (resolved.IsErr()) {
        ADD_FAILURE() << resolved.GetError().Message();
        context.valid = false;
        return;
    }
    const auto& limits = resolved.Unwrap();

    float actualFirst = limits.firstMinimum;
    if (!limits.minimumsCompressed) {
        const float firstLower = std::max(limits.firstMinimum, available - limits.secondMaximum);
        const float firstUpper = std::min(limits.firstMaximum, available - limits.secondMinimum);
        if (firstLower > firstUpper) {
            ADD_FAILURE() << "Fuzz generated an infeasible maximum constraint pair";
            context.valid = false;
            return;
        }
        actualFirst = std::clamp(available * split->splitRatio, firstLower, firstUpper);
    }
    const float actualSecond = available - actualFirst;

    if (context.assertInvariants) {
        EXPECT_TRUE(std::isfinite(actualFirst));
        EXPECT_TRUE(std::isfinite(actualSecond));
        EXPECT_GE(actualFirst, 0.0F);
        EXPECT_GE(actualSecond, 0.0F);
        EXPECT_GE(actualFirst, limits.firstMinimum - kGeometryEpsilon);
        EXPECT_GE(actualSecond, limits.secondMinimum - kGeometryEpsilon);
        EXPECT_NEAR(actualFirst + actualSecond, available, kGeometryEpsilon);
        if (!limits.minimumsCompressed) {
            EXPECT_LE(actualFirst, limits.firstMaximum + kGeometryEpsilon);
            EXPECT_LE(actualSecond, limits.secondMaximum + kGeometryEpsilon);
        }
    }
    RecordFloat(context.bits, actualFirst);
    RecordFloat(context.bits, actualSecond);

    duct::dgui::DguiRect firstRect = rect;
    duct::dgui::DguiRect secondRect = rect;
    if (split->axis == duct::dgui::DguiDockSplitAxis::Horizontal) {
        firstRect.max.x = firstRect.min.x + actualFirst;
        secondRect.min.x = firstRect.max.x + kDockingSeparatorSize;
    } else {
        firstRect.max.y = firstRect.min.y + actualFirst;
        secondRect.min.y = firstRect.max.y + kDockingSeparatorSize;
    }
    SolveNode(context, split->firstChild, firstRect);
    SolveNode(context, split->secondChild, secondRect);
}

using ReplayFrames = std::vector<std::vector<std::uint32_t>>;

auto Replay(const EditorPaneCatalog& catalog, std::span<const FuzzEvent> events,
            bool assertInvariants) -> ReplayFrames {
    auto modelsResult = MakeWorkspaceModels(catalog);
    if (modelsResult.IsErr()) {
        ADD_FAILURE() << modelsResult.GetError().Message();
        return {};
    }
    auto models = std::move(modelsResult).Unwrap();
    std::size_t activeWorkspace = 0;
    float hostWidth = 1920.0F;
    float hostHeight = 1080.0F;
    bool workTrayOpen = true;
    ReplayFrames frames;
    frames.reserve(events.size());

    for (const auto& event : events) {
        auto& active = models[activeWorkspace];
        switch (event.action) {
        case FuzzAction::ResizeHost:
            hostWidth = 1.0F + static_cast<float>(event.first % 3200U);
            hostHeight = 1.0F + static_cast<float>(event.second % 1800U);
            break;
        case FuzzAction::DragSplitter: {
            std::vector<duct::dgui::DguiDockSemanticNode*> splits;
            for (auto& node : active.topology.nodes) {
                if (std::holds_alternative<duct::dgui::DguiDockSplitNode>(node.content)) {
                    splits.push_back(&node);
                }
            }
            if (!splits.empty()) {
                auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(
                    &splits[event.first % splits.size()]->content);
                split->splitRatio = static_cast<float>(1U + event.second % 998U) / 1000.0F;
            }
            break;
        }
        case FuzzAction::ToggleWorkTray:
            workTrayOpen = !workTrayOpen;
            break;
        case FuzzAction::SwitchWorkspace:
            activeWorkspace = event.first % models.size();
            break;
        }

        auto& current = models[activeWorkspace];
        auto model = BuildEditorWorkspaceDockModel({
            .catalog = &catalog,
            .topology = &current.topology,
            .panes = current.panes,
            .workspaceKind = current.kind,
            .uiScale = 1.0F,
            .hostExtent = {.x = hostWidth, .y = hostHeight},
            .collapsedWorkTrayExtent = 24.0F,
            .workTrayOpen = workTrayOpen,
        });
        if (model.IsErr()) {
            ADD_FAILURE() << model.GetError().Message();
            return {};
        }
        auto constraints = duct::dgui::ResolveDguiDockTopologySplitConstraints(
            model.Unwrap(), kDockingSeparatorSize);
        if (constraints.IsErr()) {
            ADD_FAILURE() << constraints.GetError().Message();
            return {};
        }

        std::vector<std::uint32_t> frameBits;
        frameBits.reserve(model.Unwrap().nodes.size() * 4U + 2U);
        RecordFloat(frameBits, hostWidth);
        RecordFloat(frameBits, hostHeight);
        SolveContext solve{
            .topology = model.Unwrap(),
            .constraints = constraints.Unwrap(),
            .bits = frameBits,
            .assertInvariants = assertInvariants,
        };
        if (model.Unwrap().root.has_value()) {
            SolveNode(solve, *model.Unwrap().root,
                      {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = hostWidth, .y = hostHeight}});
        }
        if (!solve.valid) {
            return {};
        }
        auto validCapture = duct::dgui::ValidateDguiDockTopology(model.Unwrap());
        if (validCapture.IsErr()) {
            ADD_FAILURE() << validCapture.GetError().Message();
            return {};
        }
        frames.push_back(std::move(frameBits));
    }
    return frames;
}

TEST(EditorDockConstraintFuzz, RandomSequenceSatisfiesEffectiveConstraintInvariants) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto events = MakeEvents();

    const auto frames = Replay(catalog.Unwrap(), events, true);

    EXPECT_EQ(frames.size(), kFuzzIterationCount);
}

TEST(EditorDockConstraintFuzz, FixedSeedReplayIsBitwiseDeterministicPerFrame) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto events = MakeEvents();

    const auto first = Replay(catalog.Unwrap(), events, false);
    const auto second = Replay(catalog.Unwrap(), events, false);

    ASSERT_EQ(first.size(), kFuzzIterationCount);
    ASSERT_EQ(second.size(), kFuzzIterationCount);
    for (std::size_t frame = 0; frame < kFuzzIterationCount; ++frame) {
        EXPECT_EQ(first[frame], second[frame]) << "frame " << frame;
    }
}

} // namespace
