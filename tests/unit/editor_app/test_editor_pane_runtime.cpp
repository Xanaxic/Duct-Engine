#include "editor-app/app/workspace/editor_pane_runtime.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto DockHost(EditorDockRegion region) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{21U + static_cast<std::uint64_t>(region)};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{1000U + value};
}

auto RegionFor(EditorPaneKind kind) -> EditorDockRegion {
    switch (kind) {
    case EditorPaneKind::SceneViewport:
        return EditorDockRegion::Documents;
    case EditorPaneKind::Hierarchy:
    case EditorPaneKind::Inspector:
        return EditorDockRegion::Panels;
    case EditorPaneKind::AssetBrowser:
    case EditorPaneKind::Console:
    case EditorPaneKind::OutputLog:
        return EditorDockRegion::Utilities;
    default:
        return EditorDockRegion::Documents;
    }
}

auto ScenePane(std::uint64_t value, EditorPaneKind kind) -> EditorPaneInstanceState {
    const auto region = RegionFor(kind);
    return {
        .id = Pane(value),
        .kind = kind,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .workspace = Workspace(1),
        .dockPane = DockPane(value),
        .windowHost = Window(11),
        .dockHost = DockHost(region),
        .open = true,
    };
}

auto ScenePanes() -> std::vector<EditorPaneInstanceState> {
    return {
        ScenePane(1, EditorPaneKind::SceneViewport), ScenePane(2, EditorPaneKind::Hierarchy),
        ScenePane(3, EditorPaneKind::Inspector),     ScenePane(4, EditorPaneKind::AssetBrowser),
        ScenePane(5, EditorPaneKind::Console),       ScenePane(6, EditorPaneKind::OutputLog),
    };
}

auto BuiltInCatalog() -> EditorPaneCatalog {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    EXPECT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    return std::move(catalog).Unwrap();
}

auto RegionTopology(const EditorPaneCatalog& catalog,
                    const std::vector<EditorPaneInstanceState>& panes, EditorDockRegion region)
    -> duct::dgui::DguiDockTopologySnapshot {
    auto topology =
        BuildEditorWorkspaceRegionPreset(catalog, {.workspaceKind = EditorWorkspaceKind::Scene,
                                                   .region = region,
                                                   .dockHost = DockHost(region),
                                                   .panes = panes});
    EXPECT_TRUE(topology.IsOk()) << topology.GetError().Message();
    return std::move(topology).Unwrap();
}

auto CreateSceneRuntime() -> EditorPaneRuntime {
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = ScenePanes()});
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    return std::move(created).Unwrap();
}

template <typename Effect>
auto FindEffect(const EditorPaneRuntimeMutation& mutation) -> const Effect* {
    const auto found = std::ranges::find_if(mutation.effects, [](const auto& effect) {
        return std::holds_alternative<Effect>(effect);
    });
    return found == mutation.effects.end() ? nullptr : &std::get<Effect>(*found);
}

static_assert(!std::is_convertible_v<EditorPaneInstanceId, duct::dgui::DguiDockPaneId>);
static_assert(!std::is_convertible_v<duct::dgui::DguiDockPaneId, EditorPaneInstanceId>);

TEST(EditorPaneCatalog, BuiltInsDeclareRegionPoliciesWithoutFloating) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();

    const auto expected = std::vector{
        std::pair{EditorPaneKind::SceneViewport, EditorDockRegion::Documents},
        std::pair{EditorPaneKind::Hierarchy, EditorDockRegion::Panels},
        std::pair{EditorPaneKind::Inspector, EditorDockRegion::Panels},
        std::pair{EditorPaneKind::AssetBrowser, EditorDockRegion::Utilities},
        std::pair{EditorPaneKind::Console, EditorDockRegion::Utilities},
        std::pair{EditorPaneKind::OutputLog, EditorDockRegion::Utilities},
    };
    for (const auto& [kind, region] : expected) {
        auto definition = catalog.Unwrap().Definition(kind);
        ASSERT_TRUE(definition.IsOk()) << definition.GetError().Message();
        EXPECT_EQ(definition.Unwrap().get().region, region);
        EXPECT_FALSE(definition.Unwrap().get().canFloat);
        EXPECT_EQ(definition.Unwrap().get().canClose, kind != EditorPaneKind::SceneViewport);
    }
    EXPECT_TRUE(std::ranges::none_of(
        catalog.Unwrap().Definitions(), [](const EditorPaneDefinition& definition) {
            return definition.stableName.find("toolbox") != std::string::npos;
        }));
}

TEST(EditorPaneCatalog, RejectsAnInvalidRegionPolicy) {
    auto builtIn = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(builtIn.IsOk()) << builtIn.GetError().Message();
    auto definitions = builtIn.Unwrap().Definitions();
    definitions.front().region = static_cast<EditorDockRegion>(3);

    auto invalid = EditorPaneCatalog::Create(std::move(definitions));

    EXPECT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorPaneRuntime, CapturesReturnAnchorsWithinTheirRegion) {
    auto runtime = CreateSceneRuntime();
    const auto panels =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Panels);
    const auto utilities =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Utilities);

    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(2), panels).IsOk());
    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(5), utilities).IsOk());

    const auto& hierarchy = runtime.State().panes[1].returnAnchor;
    ASSERT_TRUE(hierarchy.has_value());
    EXPECT_EQ(hierarchy->region, EditorDockRegion::Panels);
    EXPECT_EQ(hierarchy->sibling, Pane(3));
    EXPECT_EQ(hierarchy->splitDirection, EditorDockSplitDirection::Vertical);
    EXPECT_EQ(hierarchy->placement, EditorDockPlacementRelative::Before);
    EXPECT_FLOAT_EQ(hierarchy->splitRatio, 0.42F);

    const auto& console = runtime.State().panes[4].returnAnchor;
    ASSERT_TRUE(console.has_value());
    EXPECT_EQ(console->region, EditorDockRegion::Utilities);
    EXPECT_EQ(console->sibling, Pane(4));
    EXPECT_EQ(console->placement, EditorDockPlacementRelative::Tab);
    EXPECT_EQ(console->tabIndex, 1U);
}

TEST(EditorPaneRuntime, RejectsCrossRegionReturnAnchorState) {
    auto panes = ScenePanes();
    panes[1].returnAnchor = {
        .workspace = Workspace(1),
        .region = EditorDockRegion::Utilities,
        .splitDirection = EditorDockSplitDirection::None,
        .placement = EditorDockPlacementRelative::Tab,
        .splitRatio = 0.5F,
    };

    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = std::move(panes)});

    EXPECT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorPaneRuntime, CloseRemovesOnlyThePaneFromItsRegionTopology) {
    auto runtime = CreateSceneRuntime();
    const auto utilities =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Utilities);

    auto closed = runtime.ClosePane(Pane(5), EditorWindowHostKind::PrimaryEditor, utilities);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    const auto* applied = FindEffect<EditorApplyPaneDockTopologyEffect>(closed.Unwrap());
    ASSERT_NE(applied, nullptr);
    EXPECT_EQ(std::ranges::find(applied->topology.panes, DockPane(5),
                                &duct::dgui::DguiDockPaneTopology::id),
              applied->topology.panes.end());
    EXPECT_FALSE(runtime.State().panes[4].open);
    ASSERT_TRUE(runtime.State().panes[4].returnAnchor.has_value());
    EXPECT_EQ(runtime.State().panes[4].returnAnchor->region, EditorDockRegion::Utilities);
    EXPECT_NE(FindEffect<EditorPersistPaneLayoutEffect>(closed.Unwrap()), nullptr);
}

TEST(EditorPaneRuntime, CollapsedParentStillResolvesThroughStableSibling) {
    auto runtime = CreateSceneRuntime();
    const auto panels =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Panels);
    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(2), panels).IsOk());
    auto withoutHierarchy = runtime.ClosePane(Pane(2), EditorWindowHostKind::PrimaryEditor, panels);
    ASSERT_TRUE(withoutHierarchy.IsOk()) << withoutHierarchy.GetError().Message();
    const auto* applied = FindEffect<EditorApplyPaneDockTopologyEffect>(withoutHierarchy.Unwrap());
    ASSERT_NE(applied, nullptr);

    auto returned = runtime.ResolveReturnAnchor(Pane(2), Workspace(1), EditorWorkspaceKind::Scene,
                                                applied->topology);

    ASSERT_TRUE(returned.IsOk()) << returned.GetError().Message();
    EXPECT_FALSE(returned.Unwrap().usedPreset);
    EXPECT_FALSE(returned.Unwrap().recoveryReason.has_value());
    EXPECT_EQ(returned.Unwrap().anchor.region, EditorDockRegion::Panels);
    EXPECT_EQ(returned.Unwrap().anchor.sibling, Pane(3));
    EXPECT_EQ(returned.Unwrap().anchor.placement, EditorDockPlacementRelative::Before);
    EXPECT_FLOAT_EQ(returned.Unwrap().anchor.splitRatio, 0.42F);
}

TEST(EditorPaneRuntime, MissingSiblingFallsBackToDeterministicPreset) {
    auto panes = ScenePanes();
    panes[1].returnAnchor = {
        .workspace = Workspace(1),
        .region = EditorDockRegion::Panels,
        .sibling = Pane(999),
        .splitDirection = EditorDockSplitDirection::Vertical,
        .placement = EditorDockPlacementRelative::Before,
        .splitRatio = 0.42F,
    };
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = std::move(panes)});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const auto panels =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Panels);

    auto returned =
        runtime.ResolveReturnAnchor(Pane(2), Workspace(1), EditorWorkspaceKind::Scene, panels);

    ASSERT_TRUE(returned.IsOk()) << returned.GetError().Message();
    EXPECT_TRUE(returned.Unwrap().usedPreset);
    EXPECT_EQ(returned.Unwrap().recoveryReason, EditorPaneRecoveryReason::InvalidReturnAnchor);
}

TEST(EditorPaneRuntime, ClosedSiblingUsesExpectedPresetRecovery) {
    auto panes = ScenePanes();
    panes[1].returnAnchor = {
        .workspace = Workspace(1),
        .region = EditorDockRegion::Panels,
        .sibling = Pane(3),
        .splitDirection = EditorDockSplitDirection::Vertical,
        .placement = EditorDockPlacementRelative::Before,
        .splitRatio = 0.42F,
    };
    for (const std::size_t index : {1U, 2U}) {
        panes[index].open = false;
        panes[index].windowHost.reset();
        panes[index].dockHost.reset();
    }
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = std::move(panes)});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const auto panels =
        RegionTopology(runtime.Catalog(), runtime.State().panes, EditorDockRegion::Panels);

    auto returned =
        runtime.ResolveReturnAnchor(Pane(2), Workspace(1), EditorWorkspaceKind::Scene, panels);

    ASSERT_TRUE(returned.IsOk()) << returned.GetError().Message();
    EXPECT_TRUE(returned.Unwrap().usedPreset);
    EXPECT_EQ(returned.Unwrap().recoveryReason, EditorPaneRecoveryReason::ReturnAnchorUnavailable);
}

TEST(EditorPaneRuntime, BuiltInPaneCannotEnterRawFloatingNormalization) {
    auto runtime = CreateSceneRuntime();
    const duct::dgui::DguiDockTopologySnapshot floating{
        .host = DockHost(EditorDockRegion::Utilities),
        .root = scene_preset_nodes::Utilities,
        .nodes = {{.id = scene_preset_nodes::Utilities, .content = duct::dgui::DguiDockLeafNode{}}},
        .panes = {{.id = DockPane(4),
                   .semanticNode = scene_preset_nodes::Utilities,
                   .docked = false,
                   .rawFloating = true}},
    };

    auto prepared = runtime.PrepareRawFloatingNormalization({
        .pane = Pane(4),
        .sourceTopology = floating,
        .targetWindowHost = Window(22),
        .targetDockHost = duct::dgui::DguiDockHostId{99},
        .targetRoot = duct::dgui::DguiDockSemanticNodeId{999},
    });

    EXPECT_TRUE(prepared.IsErr());
    EXPECT_EQ(prepared.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(runtime.RawFloatingState(), EditorRawFloatingNormalizationState::Idle);
}

} // namespace
