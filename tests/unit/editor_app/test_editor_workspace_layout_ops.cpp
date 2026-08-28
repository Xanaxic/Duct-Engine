#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::Result;
using namespace duct::editor;

class StubPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

[[nodiscard]] auto PaneKey(std::string_view value) -> EditorPaneStableKey {
    return EditorPaneStableKey{.value = std::string(value)};
}

[[nodiscard]] auto MakeDescriptor(std::string_view stableKey) -> EditorPaneDescriptor {
    return {
        .stableKey = PaneKey(stableKey),
        .title = "Pane",
        .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        .category = EditorPaneCategory::Panel,
        .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                        EditorPaneCapabilities::Split,
        .sizeContract =
            EditorWorkspaceSizeContract{
                .ideal = {.width = 320.0F, .height = 320.0F},
                .usableMinimum = {.width = 240.0F, .height = 180.0F},
                .emergencyMinimum = {.width = 180.0F, .height = 100.0F},
            },
        .provider = std::make_unique<StubPaneProvider>(),
    };
}

[[nodiscard]] auto FreezeRegistry(std::initializer_list<std::string_view> stableKeys)
    -> FrozenEditorPaneRegistry {
    EditorPaneRegistry registry;
    for (const auto stableKey : stableKeys) {
        registry.RegisterPane(MakeDescriptor(stableKey)).Unwrap();
    }
    return std::move(registry.Freeze()).Unwrap();
}

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

[[nodiscard]] auto AddSinglePaneGroupNode(EditorWorkspaceNodeArena& nodes,
                                          const EditorPaneStableKey& pane)
    -> EditorWorkspaceNodeId {
    return AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {pane}, .activePane = pane});
}

struct WorkspaceFixture {
    EditorWorkspaceLayout layout;
    EditorWorkspaceNodeId viewport;
    EditorWorkspaceNodeId paneGroup;
};

struct PaneTabTransferFixture {
    EditorWorkspaceLayout layout;
    EditorWorkspaceNodeId viewport;
    EditorWorkspaceNodeId sourceGroup;
    EditorWorkspaceNodeId destinationGroup;
    EditorWorkspaceNodeId groupSplit;
};

[[nodiscard]] auto MakePaneTabTransferFixture(
    std::vector<EditorPaneStableKey> sourceTabs = {PaneKey("scene.hierarchy"),
                                                   PaneKey("scene.inspector"),
                                                   PaneKey("scene.assets")},
    EditorPaneStableKey sourceActivePane = PaneKey("scene.inspector"),
    std::vector<EditorPaneStableKey> destinationTabs = {PaneKey("scene.console"),
                                                        PaneKey("scene.output")},
    EditorPaneStableKey destinationActivePane = PaneKey("scene.console"))
    -> PaneTabTransferFixture {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = std::move(sourceTabs),
                                                .activePane = std::move(sourceActivePane),
                                            });
    const auto destinationGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                     .tabs = std::move(destinationTabs),
                                                     .activePane = std::move(destinationActivePane),
                                                 });
    const auto groupSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::TopBottom,
                                               .first = sourceGroup,
                                               .second = destinationGroup,
                                               .ratio = 0.5F,
                                           });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = groupSplit,
                                         .ratio = 0.7F,
                                     });
    return {
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .viewport = viewport,
        .sourceGroup = sourceGroup,
        .destinationGroup = destinationGroup,
        .groupSplit = groupSplit,
    };
}

[[nodiscard]] auto MakeWorkspaceFixture() -> WorkspaceFixture {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto assets = PaneKey("scene.assets");
    const auto paneGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                              .tabs = {hierarchy, inspector, assets},
                                              .activePane = inspector,
                                          });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = paneGroup,
                                         .ratio = 0.7F,
                                     });
    return {
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .viewport = viewport,
        .paneGroup = paneGroup,
    };
}

[[nodiscard]] auto PaneGroup(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId node)
    -> const EditorWorkspacePaneGroup& {
    return std::get<EditorWorkspacePaneGroup>(layout.nodes.Nodes()[node.Value() - 1U].content);
}

[[nodiscard]] auto BinarySplit(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId node)
    -> const EditorWorkspaceBinarySplit& {
    return std::get<EditorWorkspaceBinarySplit>(layout.nodes.Nodes()[node.Value() - 1U].content);
}

TEST(EditorWorkspaceLayoutQuery, ReportsSubtreeMembership) {
    auto fixture = MakeWorkspaceFixture();

    auto containsPane = EditorWorkspaceSubtreeContainsNode(
        fixture.layout, fixture.layout.primaryRoot, fixture.paneGroup);
    ASSERT_TRUE(containsPane.IsOk()) << containsPane.GetError().Message();
    EXPECT_TRUE(containsPane.Unwrap());

    auto paneContainsViewport =
        EditorWorkspaceSubtreeContainsNode(fixture.layout, fixture.paneGroup, fixture.viewport);
    ASSERT_TRUE(paneContainsViewport.IsOk()) << paneContainsViewport.GetError().Message();
    EXPECT_FALSE(paneContainsViewport.Unwrap());
}

TEST(EditorWorkspaceLayoutQuery, RejectsUnknownNodeIdentity) {
    auto fixture = MakeWorkspaceFixture();
    const EditorWorkspaceNodeId unknown{999U};

    auto contains =
        EditorWorkspaceSubtreeContainsNode(fixture.layout, fixture.layout.primaryRoot, unknown);

    ASSERT_TRUE(contains.IsErr());
    EXPECT_EQ(contains.GetError().Message(), "Workspace subtree query references an unknown node");
}

struct WorkspaceNodeSnapshot {
    std::uint32_t id = 0;
    std::size_t contentIndex = 0;
    std::vector<std::string> tabs;
    std::string activePane;
    int splitAxis = 0;
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    float ratio = 0.0F;

    friend auto operator==(const WorkspaceNodeSnapshot&, const WorkspaceNodeSnapshot&)
        -> bool = default;
};

struct WorkspaceLayoutSnapshot {
    std::uint32_t primaryRoot = 0;
    std::vector<EditorWorkspaceFloatingRoot> floatingRoots;
    std::vector<WorkspaceNodeSnapshot> nodes;

    friend auto operator==(const WorkspaceLayoutSnapshot&, const WorkspaceLayoutSnapshot&)
        -> bool = default;
};

[[nodiscard]] auto CaptureLayout(const EditorWorkspaceLayout& layout) -> WorkspaceLayoutSnapshot {
    WorkspaceLayoutSnapshot snapshot{.primaryRoot = layout.primaryRoot.Value(),
                                     .floatingRoots = layout.floatingRoots};
    for (const auto& node : layout.nodes.Nodes()) {
        WorkspaceNodeSnapshot nodeSnapshot{
            .id = node.id.Value(),
            .contentIndex = node.content.index(),
        };
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content)) {
            for (const auto& pane : group->tabs) {
                nodeSnapshot.tabs.push_back(pane.value);
            }
            nodeSnapshot.activePane = group->activePane.value;
        } else if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content)) {
            nodeSnapshot.splitAxis = static_cast<int>(split->axis);
            nodeSnapshot.first = split->first.Value();
            nodeSnapshot.second = split->second.Value();
            nodeSnapshot.ratio = split->ratio;
        }
        snapshot.nodes.push_back(std::move(nodeSnapshot));
    }
    return snapshot;
}

[[nodiscard]] auto FloatingRoot(EditorWorkspaceNodeId root) -> EditorWorkspaceFloatingRoot {
    return {.root = root,
            .logicalRect = {.x = 100.0F, .y = 100.0F, .width = 640.0F, .height = 480.0F}};
}

TEST(EditorWorkspaceLayoutNormalization, RemovesEmptyFloatingRoot) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto emptyGroup = AddNode(nodes, EditorWorkspacePaneGroup{});
    EditorWorkspaceLayout layout{
        .primaryRoot = viewport,
        .floatingRoots = {FloatingRoot(emptyGroup)},
        .nodes = std::move(nodes),
    };

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(layout.primaryRoot, EditorWorkspaceNodeId{1});
    EXPECT_TRUE(layout.floatingRoots.empty());
    ASSERT_EQ(layout.nodes.Nodes().size(), 1U);
    EXPECT_TRUE(
        std::holds_alternative<EditorWorkspaceViewportLeaf>(layout.nodes.Nodes().front().content));
    auto registry = FreezeRegistry({});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspaceLayoutNormalization, CollapsesNestedEmptyBranches) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto firstEmptyGroup = AddNode(nodes, EditorWorkspacePaneGroup{});
    const auto secondEmptyGroup = AddNode(nodes, EditorWorkspacePaneGroup{});
    const auto emptySplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::TopBottom,
                                               .first = firstEmptyGroup,
                                               .second = secondEmptyGroup,
                                               .ratio = 0.5F,
                                           });
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto paneGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                              .tabs = {hierarchy},
                                              .activePane = hierarchy,
                                          });
    const auto branch = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::LeftRight,
                                           .first = emptySplit,
                                           .second = paneGroup,
                                           .ratio = 0.4F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = branch,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_EQ(layout.nodes.Nodes().size(), 3U);
    EXPECT_EQ(layout.primaryRoot, EditorWorkspaceNodeId{3});
    EXPECT_EQ(PaneGroup(layout, EditorWorkspaceNodeId{2}).tabs, (std::vector{hierarchy}));
    const auto& normalizedRoot = BinarySplit(layout, layout.primaryRoot);
    EXPECT_EQ(normalizedRoot.first, EditorWorkspaceNodeId{1});
    EXPECT_EQ(normalizedRoot.second, EditorWorkspaceNodeId{2});
    EXPECT_FLOAT_EQ(normalizedRoot.ratio, 0.7F);
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspaceLayoutNormalization, MapsCollapsedBranchesToRetainedNodes) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto emptyGroup = AddNode(nodes, EditorWorkspacePaneGroup{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto paneGroup = AddSinglePaneGroupNode(nodes, hierarchy);
    const auto branch = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::TopBottom,
                                           .first = emptyGroup,
                                           .second = paneGroup,
                                           .ratio = 0.4F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = branch,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto remap = std::move(result).Unwrap();
    EXPECT_EQ(std::move(remap.Resolve(viewport)).Unwrap(), EditorWorkspaceNodeId{1});
    EXPECT_EQ(std::move(remap.Resolve(paneGroup)).Unwrap(), EditorWorkspaceNodeId{2});
    EXPECT_EQ(std::move(remap.Resolve(branch)).Unwrap(), EditorWorkspaceNodeId{2});
    EXPECT_EQ(std::move(remap.Resolve(root)).Unwrap(), EditorWorkspaceNodeId{3});
    auto removed = remap.Resolve(emptyGroup);
    ASSERT_TRUE(removed.IsErr());
    EXPECT_EQ(removed.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutNormalization, PreservesLayoutThatNeedsNoStructuralChanges) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = NormalizeEditorWorkspaceLayout(fixture.layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspaceLayoutNormalization, CanonicalizesSameAxisBranchesWithoutChangingLeafExtents) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup = AddSinglePaneGroupNode(nodes, hierarchy);
    const auto leadingSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                 .first = viewport,
                                                 .second = hierarchyGroup,
                                                 .ratio = 0.25F,
                                             });
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = AddSinglePaneGroupNode(nodes, inspector);
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = leadingSplit,
                                         .second = inspectorGroup,
                                         .ratio = 0.6F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& normalizedRoot = BinarySplit(layout, layout.primaryRoot);
    ASSERT_EQ(normalizedRoot.first, viewport);
    ASSERT_EQ(normalizedRoot.second, leadingSplit);
    EXPECT_NEAR(normalizedRoot.ratio, 0.15F, 0.000001F);
    const auto& trailingSplit = BinarySplit(layout, normalizedRoot.second);
    EXPECT_EQ(trailingSplit.first, hierarchyGroup);
    EXPECT_EQ(trailingSplit.second, inspectorGroup);
    EXPECT_NEAR(trailingSplit.ratio, 0.45F / 0.85F, 0.000001F);
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspaceLayoutNormalization, PreservesCanonicalSameAxisBranchesAcrossRepeatedCalls) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup = AddSinglePaneGroupNode(nodes, hierarchy);
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = AddSinglePaneGroupNode(nodes, inspector);
    const auto trailingSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                  .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                  .first = hierarchyGroup,
                                                  .second = inspectorGroup,
                                                  .ratio = 0.4F,
                                              });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = trailingSplit,
                                         .ratio = 0.2F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};
    const auto before = CaptureLayout(layout);

    auto firstResult = NormalizeEditorWorkspaceLayout(layout);
    auto secondResult = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspaceLayoutNormalization, CanonicalizesSameAxisBranchesInFloatingTree) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto consoleGroup = AddSinglePaneGroupNode(nodes, console);
    const auto output = PaneKey("scene.output");
    const auto outputGroup = AddSinglePaneGroupNode(nodes, output);
    const auto leadingSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                 .first = consoleGroup,
                                                 .second = outputGroup,
                                                 .ratio = 0.5F,
                                             });
    const auto assets = PaneKey("scene.assets");
    const auto assetsGroup = AddSinglePaneGroupNode(nodes, assets);
    const auto floatingRoot = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                 .first = leadingSplit,
                                                 .second = assetsGroup,
                                                 .ratio = 0.6F,
                                             });
    EditorWorkspaceLayout layout{
        .primaryRoot = viewport,
        .floatingRoots = {FloatingRoot(floatingRoot)},
        .nodes = std::move(nodes),
    };

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_EQ(layout.floatingRoots.size(), 1U);
    const auto& normalizedRoot = BinarySplit(layout, layout.floatingRoots.front().root);
    ASSERT_EQ(normalizedRoot.first, consoleGroup);
    ASSERT_EQ(normalizedRoot.second, leadingSplit);
    EXPECT_NEAR(normalizedRoot.ratio, 0.3F, 0.000001F);
    const auto& trailingSplit = BinarySplit(layout, normalizedRoot.second);
    EXPECT_EQ(trailingSplit.first, outputGroup);
    EXPECT_EQ(trailingSplit.second, assetsGroup);
    EXPECT_NEAR(trailingSplit.ratio, 0.3F / 0.7F, 0.000001F);
}

TEST(EditorWorkspaceLayoutNormalization, CanonicalizesEveryLeadingBranchInSameAxisChain) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup = AddSinglePaneGroupNode(nodes, hierarchy);
    const auto firstSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::LeftRight,
                                               .first = viewport,
                                               .second = hierarchyGroup,
                                               .ratio = 0.2F,
                                           });
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = AddSinglePaneGroupNode(nodes, inspector);
    const auto secondSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                .first = firstSplit,
                                                .second = inspectorGroup,
                                                .ratio = 0.5F,
                                            });
    const auto assets = PaneKey("scene.assets");
    const auto assetsGroup = AddSinglePaneGroupNode(nodes, assets);
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = secondSplit,
                                         .second = assetsGroup,
                                         .ratio = 0.8F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& normalizedRoot = BinarySplit(layout, layout.primaryRoot);
    ASSERT_EQ(normalizedRoot.first, viewport);
    ASSERT_EQ(normalizedRoot.second, secondSplit);
    EXPECT_NEAR(normalizedRoot.ratio, 0.08F, 0.000001F);
    const auto& middleSplit = BinarySplit(layout, normalizedRoot.second);
    ASSERT_EQ(middleSplit.first, hierarchyGroup);
    ASSERT_EQ(middleSplit.second, firstSplit);
    EXPECT_NEAR(middleSplit.ratio, 0.32F / 0.92F, 0.000001F);
    const auto& trailingSplit = BinarySplit(layout, middleSplit.second);
    EXPECT_EQ(trailingSplit.first, inspectorGroup);
    EXPECT_EQ(trailingSplit.second, assetsGroup);
    EXPECT_NEAR(trailingSplit.ratio, 0.4F / 0.6F, 0.000001F);
}

TEST(EditorWorkspaceLayoutNormalization,
     PreservesLayoutWhenSameAxisLeafExtentsCannotBeRepresented) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup = AddSinglePaneGroupNode(nodes, hierarchy);
    const auto leadingSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                 .first = viewport,
                                                 .second = hierarchyGroup,
                                                 .ratio = 0.5F,
                                             });
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = AddSinglePaneGroupNode(nodes, inspector);
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = leadingSplit,
                                         .second = inspectorGroup,
                                         .ratio = (std::numeric_limits<float>::denorm_min)(),
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};
    const auto before = CaptureLayout(layout);

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspaceLayoutNormalization, RejectsOrphanNodeAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto console = PaneKey("scene.console");
    const auto orphanNode = AddNode(
        fixture.layout.nodes, EditorWorkspacePaneGroup{.tabs = {console}, .activePane = console});
    ASSERT_TRUE(orphanNode.IsValid());
    const auto before = CaptureLayout(fixture.layout);

    auto result = NormalizeEditorWorkspaceLayout(fixture.layout);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspaceLayoutNormalization, RejectsSharedNodeAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    fixture.layout.floatingRoots.push_back(FloatingRoot(fixture.destinationGroup));
    const auto before = CaptureLayout(fixture.layout);

    auto result = NormalizeEditorWorkspaceLayout(fixture.layout);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspaceLayoutNormalization, RejectsPrimaryTreeMissingViewport) {
    EditorWorkspaceNodeArena nodes;
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto paneGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                              .tabs = {hierarchy},
                                              .activePane = hierarchy,
                                          });
    EditorWorkspaceLayout layout{.primaryRoot = paneGroup, .nodes = std::move(nodes)};
    const auto before = CaptureLayout(layout);

    auto result = NormalizeEditorWorkspaceLayout(layout);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspacePaneTabActivation, SelectsPaneAndPreservesTabOrder) {
    auto fixture = MakeWorkspaceFixture();

    auto result =
        ActivateEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup, PaneKey("scene.assets"));

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& group = PaneGroup(fixture.layout, fixture.paneGroup);
    EXPECT_EQ(group.activePane, PaneKey("scene.assets"));
    EXPECT_EQ(group.tabs, (std::vector{PaneKey("scene.hierarchy"), PaneKey("scene.inspector"),
                                       PaneKey("scene.assets")}));
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector", "scene.assets"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(fixture.layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabActivation, SelectingActivePanePreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = ActivateEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                                 PaneKey("scene.inspector"));

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabActivation, RejectsPaneOutsideGroupAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        ActivateEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup, PaneKey("scene.console"));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabActivation, RejectsNonGroupNodeAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = ActivateEditorWorkspacePaneTab(fixture.layout, fixture.viewport,
                                                 PaneKey("scene.inspector"));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabActivation, RejectsUnknownGroupAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = ActivateEditorWorkspacePaneTab(fixture.layout, EditorWorkspaceNodeId{999},
                                                 PaneKey("scene.inspector"));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, MovesPaneToDestinationIndex) {
    auto fixture = MakeWorkspaceFixture();

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                             PaneKey("scene.hierarchy"), 2U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& group = PaneGroup(fixture.layout, fixture.paneGroup);
    EXPECT_EQ(group.tabs, (std::vector{PaneKey("scene.inspector"), PaneKey("scene.assets"),
                                       PaneKey("scene.hierarchy")}));
    EXPECT_EQ(group.activePane, PaneKey("scene.inspector"));
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector", "scene.assets"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(fixture.layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabMovement, MovingActivePanePreservesActiveIdentity) {
    auto fixture = MakeWorkspaceFixture();

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                             PaneKey("scene.inspector"), 0U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& group = PaneGroup(fixture.layout, fixture.paneGroup);
    EXPECT_EQ(group.tabs, (std::vector{PaneKey("scene.inspector"), PaneKey("scene.hierarchy"),
                                       PaneKey("scene.assets")}));
    EXPECT_EQ(group.activePane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspacePaneTabMovement, MovingPaneToCurrentIndexPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                             PaneKey("scene.inspector"), 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsUnknownPaneAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup, PaneKey("scene.console"), 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsDestinationOutsideGroupAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                             PaneKey("scene.inspector"), 3U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsUnknownGroupAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, EditorWorkspaceNodeId{999},
                                             PaneKey("scene.inspector"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsNonGroupNodeAndPreservesLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.viewport,
                                             PaneKey("scene.inspector"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, MovesPaneBetweenExistingGroups) {
    auto fixture = MakePaneTabTransferFixture();

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       fixture.destinationGroup, PaneKey("scene.hierarchy"), 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& source = PaneGroup(fixture.layout, fixture.sourceGroup);
    const auto& destination = PaneGroup(fixture.layout, fixture.destinationGroup);
    EXPECT_EQ(source.tabs, (std::vector{PaneKey("scene.inspector"), PaneKey("scene.assets")}));
    EXPECT_EQ(source.activePane, PaneKey("scene.inspector"));
    EXPECT_EQ(destination.tabs, (std::vector{PaneKey("scene.console"), PaneKey("scene.hierarchy"),
                                             PaneKey("scene.output")}));
    EXPECT_EQ(destination.activePane, PaneKey("scene.hierarchy"));
    auto registry = FreezeRegistry(
        {"scene.hierarchy", "scene.inspector", "scene.assets", "scene.console", "scene.output"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(fixture.layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabTransfer, SelectsRightNeighborAfterTransferringActivePane) {
    auto fixture = MakePaneTabTransferFixture();

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       fixture.destinationGroup, PaneKey("scene.inspector"), 2U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& source = PaneGroup(fixture.layout, fixture.sourceGroup);
    const auto& destination = PaneGroup(fixture.layout, fixture.destinationGroup);
    EXPECT_EQ(source.tabs, (std::vector{PaneKey("scene.hierarchy"), PaneKey("scene.assets")}));
    EXPECT_EQ(source.activePane, PaneKey("scene.assets"));
    EXPECT_EQ(destination.tabs, (std::vector{PaneKey("scene.console"), PaneKey("scene.output"),
                                             PaneKey("scene.inspector")}));
    EXPECT_EQ(destination.activePane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspacePaneTabTransfer, SelectsLeftNeighborWhenActivePaneHasNoRightNeighbor) {
    auto fixture = MakePaneTabTransferFixture();

    auto result = TransferEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, fixture.destinationGroup, PaneKey("scene.assets"), 0U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& source = PaneGroup(fixture.layout, fixture.sourceGroup);
    const auto& destination = PaneGroup(fixture.layout, fixture.destinationGroup);
    EXPECT_EQ(source.tabs, (std::vector{PaneKey("scene.hierarchy"), PaneKey("scene.inspector")}));
    EXPECT_EQ(source.activePane, PaneKey("scene.inspector"));
    EXPECT_EQ(destination.tabs, (std::vector{PaneKey("scene.assets"), PaneKey("scene.console"),
                                             PaneKey("scene.output")}));
    EXPECT_EQ(destination.activePane, PaneKey("scene.assets"));
}

TEST(EditorWorkspacePaneTabTransfer, RejectsSameSourceAndDestinationAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = TransferEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, fixture.sourceGroup, PaneKey("scene.hierarchy"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, LeavesStructuralCleanupForWorkspaceNormalization) {
    const auto hierarchy = PaneKey("scene.hierarchy");
    auto fixture = MakePaneTabTransferFixture({hierarchy}, hierarchy);
    const auto nodeCount = fixture.layout.nodes.Nodes().size();
    const auto primaryRoot = fixture.layout.primaryRoot;

    auto result = TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, hierarchy, 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(fixture.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(fixture.layout.primaryRoot, primaryRoot);
    EXPECT_TRUE(PaneGroup(fixture.layout, fixture.sourceGroup).tabs.empty());
    const auto& destination = PaneGroup(fixture.layout, fixture.destinationGroup);
    EXPECT_EQ(destination.tabs,
              (std::vector{PaneKey("scene.console"), hierarchy, PaneKey("scene.output")}));
    EXPECT_EQ(destination.activePane, hierarchy);
}

TEST(EditorWorkspacePaneTabTransfer, CandidateNormalizesAfterSecondChildSourceIsEmptied) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto destinationGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                     .tabs = {console},
                                                     .activePane = console,
                                                 });
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy},
                                                .activePane = hierarchy,
                                            });
    const auto groupSplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::TopBottom,
                                               .first = destinationGroup,
                                               .second = sourceGroup,
                                               .ratio = 0.5F,
                                           });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = groupSplit,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result =
        TransferEditorWorkspacePaneTab(layout, sourceGroup, destinationGroup, hierarchy, 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(PaneGroup(layout, sourceGroup).tabs.empty());
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    ASSERT_EQ(layout.nodes.Nodes().size(), 3U);
    EXPECT_EQ(PaneGroup(layout, EditorWorkspaceNodeId{2}).tabs, (std::vector{console, hierarchy}));
    const auto& normalizedRoot = BinarySplit(layout, layout.primaryRoot);
    EXPECT_EQ(normalizedRoot.second, EditorWorkspaceNodeId{2});
    auto registry = FreezeRegistry({"scene.console", "scene.hierarchy"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabTransfer, CandidateNormalizationRemovesEmptyFloatingSourceRoot) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto destinationGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                     .tabs = {console},
                                                     .activePane = console,
                                                 });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = destinationGroup,
                                         .ratio = 0.7F,
                                     });
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy},
                                                .activePane = hierarchy,
                                            });
    EditorWorkspaceLayout layout{
        .primaryRoot = root,
        .floatingRoots = {FloatingRoot(sourceGroup)},
        .nodes = std::move(nodes),
    };

    auto result =
        TransferEditorWorkspacePaneTab(layout, sourceGroup, destinationGroup, hierarchy, 0U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(PaneGroup(layout, sourceGroup).tabs.empty());
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    EXPECT_TRUE(layout.floatingRoots.empty());
    ASSERT_EQ(layout.nodes.Nodes().size(), 3U);
    EXPECT_EQ(PaneGroup(layout, EditorWorkspaceNodeId{2}).tabs, (std::vector{hierarchy, console}));
    auto registry = FreezeRegistry({"scene.console", "scene.hierarchy"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabTransfer, RejectsPaneOutsideSourceAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       fixture.destinationGroup, PaneKey("scene.materials"), 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsDuplicateDestinationPaneAndPreservesLayout) {
    const auto inspector = PaneKey("scene.inspector");
    auto fixture = MakePaneTabTransferFixture(
        {PaneKey("scene.hierarchy"), inspector, PaneKey("scene.assets"), PaneKey("scene.console")},
        inspector);
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       fixture.destinationGroup, PaneKey("scene.console"), 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsInvalidDestinationActivePaneAndPreservesLayout) {
    const auto hierarchy = PaneKey("scene.hierarchy");
    auto fixture = MakePaneTabTransferFixture({hierarchy}, hierarchy,
                                              {PaneKey("scene.console"), PaneKey("scene.output")},
                                              PaneKey("scene.materials"));
    const auto before = CaptureLayout(fixture.layout);

    auto result = TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, hierarchy, 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsDestinationIndexPastInsertionRange) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       fixture.destinationGroup, PaneKey("scene.hierarchy"), 3U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsNonGroupSourceAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = TransferEditorWorkspacePaneTab(
        fixture.layout, fixture.viewport, fixture.destinationGroup, PaneKey("scene.hierarchy"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsNonGroupDestinationAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                                 fixture.viewport, PaneKey("scene.hierarchy"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabTransfer, RejectsUnknownDestinationAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        TransferEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup,
                                       EditorWorkspaceNodeId{999}, PaneKey("scene.hierarchy"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, LeavesStructuralCleanupForWorkspaceNormalization) {
    auto fixture = MakePaneTabTransferFixture();
    const auto nodeCount = fixture.layout.nodes.Nodes().size();
    const auto primaryRoot = fixture.layout.primaryRoot;

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(fixture.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(fixture.layout.primaryRoot, primaryRoot);
    EXPECT_TRUE(PaneGroup(fixture.layout, fixture.sourceGroup).tabs.empty());
    const auto& destination = PaneGroup(fixture.layout, fixture.destinationGroup);
    EXPECT_EQ(destination.tabs, (std::vector{PaneKey("scene.console"), PaneKey("scene.hierarchy"),
                                             PaneKey("scene.inspector"), PaneKey("scene.assets"),
                                             PaneKey("scene.output")}));
    EXPECT_EQ(destination.activePane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspacePaneGroupMerge, CandidateNormalizationRemovesFloatingSource) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy, inspector},
                                                .activePane = inspector,
                                            });
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output");
    const auto destinationGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                     .tabs = {console, output},
                                                     .activePane = console,
                                                 });
    EditorWorkspaceLayout layout{
        .primaryRoot = viewport,
        .floatingRoots = {FloatingRoot(sourceGroup), FloatingRoot(destinationGroup)},
        .nodes = std::move(nodes),
    };

    auto result = MergeEditorWorkspacePaneGroups(layout, sourceGroup, destinationGroup, 1U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(PaneGroup(layout, sourceGroup).tabs.empty());
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    ASSERT_EQ(layout.nodes.Nodes().size(), 2U);
    ASSERT_EQ(layout.floatingRoots.size(), 1U);
    EXPECT_EQ(layout.floatingRoots.front().root, EditorWorkspaceNodeId{2});
    const auto& destination = PaneGroup(layout, layout.floatingRoots.front().root);
    EXPECT_EQ(destination.tabs, (std::vector{console, hierarchy, inspector, output}));
    EXPECT_EQ(destination.activePane, inspector);
    auto registry =
        FreezeRegistry({"scene.hierarchy", "scene.inspector", "scene.console", "scene.output"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspacePaneGroupMerge, RejectsSameSourceAndDestinationAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.sourceGroup, 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsDestinationIndexPastInsertionRange) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 3U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsOverlappingPaneAndPreservesLayout) {
    const auto inspector = PaneKey("scene.inspector");
    auto fixture = MakePaneTabTransferFixture(
        {PaneKey("scene.hierarchy"), inspector, PaneKey("scene.console")}, inspector);
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsNonGroupSourceAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.viewport,
                                                 fixture.destinationGroup, 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsNonGroupDestinationAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup, fixture.viewport, 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsInvalidSourceActivePaneAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture(
        {PaneKey("scene.hierarchy"), PaneKey("scene.inspector")}, PaneKey("scene.materials"));
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, RejectsInvalidDestinationActivePaneAndPreservesLayout) {
    auto fixture = MakePaneTabTransferFixture(
        {PaneKey("scene.hierarchy"), PaneKey("scene.inspector")}, PaneKey("scene.inspector"),
        {PaneKey("scene.console"), PaneKey("scene.output")}, PaneKey("scene.materials"));
    const auto before = CaptureLayout(fixture.layout);

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneGroupMerge, LeavesCandidateValidationToWorkspaceNormalization) {
    auto fixture = MakePaneTabTransferFixture();
    const auto materials = PaneKey("scene.materials");
    const auto orphanNode =
        AddNode(fixture.layout.nodes,
                EditorWorkspacePaneGroup{.tabs = {materials}, .activePane = materials});
    ASSERT_TRUE(orphanNode.IsValid());

    auto result = MergeEditorWorkspacePaneGroups(fixture.layout, fixture.sourceGroup,
                                                 fixture.destinationGroup, 0U);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto candidate = CaptureLayout(fixture.layout);
    auto normalized = NormalizeEditorWorkspaceLayout(fixture.layout);
    ASSERT_TRUE(normalized.IsErr());
    EXPECT_EQ(normalized.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), candidate);
}

TEST(EditorWorkspacePaneTabSplit, InsertsPaneAtDistinctTargetAndReturnsCreatedNodes) {
    auto fixture = MakePaneTabTransferFixture();

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.viewport,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.75F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& root = BinarySplit(fixture.layout, fixture.layout.primaryRoot);
    EXPECT_EQ(root.first, result.Unwrap().split);
    const auto& insertedSplit = BinarySplit(fixture.layout, result.Unwrap().split);
    EXPECT_EQ(insertedSplit.first, fixture.viewport);
    EXPECT_EQ(insertedSplit.second, result.Unwrap().paneGroup);
    EXPECT_FLOAT_EQ(insertedSplit.ratio, 0.75F);
    EXPECT_EQ(PaneGroup(fixture.layout, result.Unwrap().paneGroup).tabs,
              (std::vector{PaneKey("scene.hierarchy")}));
}

TEST(EditorWorkspacePaneTabSplit, MovesOnlySourcePaneToDistinctTarget) {
    const auto hierarchy = PaneKey("scene.hierarchy");
    auto fixture = MakePaneTabTransferFixture({hierarchy}, hierarchy);

    auto result = SplitEditorWorkspacePaneTab(fixture.layout, fixture.sourceGroup, hierarchy,
                                              fixture.viewport, EditorWorkspaceSplitAxis::LeftRight,
                                              EditorWorkspaceSplitPlacement::After, 0.75F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(PaneGroup(fixture.layout, fixture.sourceGroup).tabs.empty());
    auto normalized = NormalizeEditorWorkspaceLayout(fixture.layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    auto paneGroup = normalized.Unwrap().Resolve(result.Unwrap().paneGroup);
    ASSERT_TRUE(paneGroup.IsOk()) << paneGroup.GetError().Message();
    EXPECT_EQ(PaneGroup(fixture.layout, paneGroup.Unwrap()).tabs, (std::vector{hierarchy}));
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.console", "scene.output"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(fixture.layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabSplit, WrapsWorkspacePrimaryRoot) {
    auto fixture = MakePaneTabTransferFixture();
    const auto previousRoot = fixture.layout.primaryRoot;

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), previousRoot,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::Before, 0.2F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(fixture.layout.primaryRoot, result.Unwrap().split);
    const auto& root = BinarySplit(fixture.layout, fixture.layout.primaryRoot);
    EXPECT_EQ(root.first, result.Unwrap().paneGroup);
    EXPECT_EQ(root.second, previousRoot);
    EXPECT_FLOAT_EQ(root.ratio, 0.2F);
}

TEST(EditorWorkspacePaneTabSplit, CreatesSplitAfterNestedSourceGroup) {
    auto fixture = MakePaneTabTransferFixture();
    const auto previousNodeCount = fixture.layout.nodes.Nodes().size();

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.65F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(fixture.layout.nodes.Nodes().size(), previousNodeCount + 2U);
    const auto& parent = BinarySplit(fixture.layout, fixture.groupSplit);
    EXPECT_NE(parent.first, fixture.sourceGroup);
    const auto& insertedSplit = BinarySplit(fixture.layout, parent.first);
    EXPECT_EQ(insertedSplit.axis, EditorWorkspaceSplitAxis::LeftRight);
    EXPECT_EQ(insertedSplit.first, fixture.sourceGroup);
    EXPECT_FLOAT_EQ(insertedSplit.ratio, 0.65F);
    const auto& detached = PaneGroup(fixture.layout, insertedSplit.second);
    EXPECT_EQ(detached.tabs, (std::vector{PaneKey("scene.hierarchy")}));
    EXPECT_EQ(detached.activePane, PaneKey("scene.hierarchy"));
    const auto& source = PaneGroup(fixture.layout, fixture.sourceGroup);
    EXPECT_EQ(source.tabs, (std::vector{PaneKey("scene.inspector"), PaneKey("scene.assets")}));
    EXPECT_EQ(source.activePane, PaneKey("scene.inspector"));
    auto registry = FreezeRegistry(
        {"scene.hierarchy", "scene.inspector", "scene.assets", "scene.console", "scene.output"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(fixture.layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabSplit, CreatesSplitBeforeSourceGroup) {
    auto fixture = MakePaneTabTransferFixture();

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.assets"), fixture.sourceGroup,
        EditorWorkspaceSplitAxis::TopBottom, EditorWorkspaceSplitPlacement::Before, 0.3F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& parent = BinarySplit(fixture.layout, fixture.groupSplit);
    const auto& insertedSplit = BinarySplit(fixture.layout, parent.first);
    EXPECT_EQ(insertedSplit.axis, EditorWorkspaceSplitAxis::TopBottom);
    EXPECT_EQ(insertedSplit.second, fixture.sourceGroup);
    EXPECT_FLOAT_EQ(insertedSplit.ratio, 0.3F);
    const auto& detached = PaneGroup(fixture.layout, insertedSplit.first);
    EXPECT_EQ(detached.tabs, (std::vector{PaneKey("scene.assets")}));
    EXPECT_EQ(detached.activePane, PaneKey("scene.assets"));
}

TEST(EditorWorkspacePaneTabSplit, SelectsRightNeighborAfterSplittingActivePane) {
    auto fixture = MakePaneTabTransferFixture();

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.inspector"), fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(PaneGroup(fixture.layout, fixture.sourceGroup).activePane, PaneKey("scene.assets"));
}

TEST(EditorWorkspacePaneTabSplit, SelectsLeftNeighborWhenActivePaneHasNoRightNeighbor) {
    const auto assets = PaneKey("scene.assets");
    auto fixture = MakePaneTabTransferFixture(
        {PaneKey("scene.hierarchy"), PaneKey("scene.inspector"), assets}, assets);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, assets, fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(PaneGroup(fixture.layout, fixture.sourceGroup).activePane,
              PaneKey("scene.inspector"));
}

TEST(EditorWorkspacePaneTabSplit, ReplacesFloatingRootWithCreatedSplit) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output");
    const auto floatingGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {console, output}, .activePane = output});
    EditorWorkspaceLayout layout{
        .primaryRoot = viewport,
        .floatingRoots = {FloatingRoot(floatingGroup)},
        .nodes = std::move(nodes),
    };

    auto result = SplitEditorWorkspacePaneTab(layout, floatingGroup, output, floatingGroup,
                                              EditorWorkspaceSplitAxis::TopBottom,
                                              EditorWorkspaceSplitPlacement::After, 0.4F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_EQ(layout.floatingRoots.size(), 1U);
    EXPECT_NE(layout.floatingRoots.front().root, floatingGroup);
    const auto& split = BinarySplit(layout, layout.floatingRoots.front().root);
    EXPECT_EQ(split.first, floatingGroup);
    EXPECT_FLOAT_EQ(split.ratio, 0.4F);
    EXPECT_EQ(PaneGroup(layout, split.second).tabs, (std::vector{output}));
    auto registry = FreezeRegistry({"scene.console", "scene.output"});
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, registry).IsOk());
}

TEST(EditorWorkspacePaneTabSplit, ReplacesSecondChildAttachmentWithCreatedSplit) {
    auto fixture = MakePaneTabTransferFixture();

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.destinationGroup, PaneKey("scene.output"), fixture.destinationGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::Before, 0.45F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& parent = BinarySplit(fixture.layout, fixture.groupSplit);
    EXPECT_NE(parent.second, fixture.destinationGroup);
    const auto& insertedSplit = BinarySplit(fixture.layout, parent.second);
    EXPECT_EQ(insertedSplit.second, fixture.destinationGroup);
    EXPECT_FLOAT_EQ(insertedSplit.ratio, 0.45F);
    EXPECT_EQ(PaneGroup(fixture.layout, insertedSplit.first).tabs,
              (std::vector{PaneKey("scene.output")}));
}

TEST(EditorWorkspacePaneTabSplit, RejectsOnlySourcePaneSplitAgainstSameGroup) {
    const auto hierarchy = PaneKey("scene.hierarchy");
    auto fixture = MakePaneTabTransferFixture({hierarchy}, hierarchy);
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, hierarchy, fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsPaneOutsideSourceGroup) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.materials"), fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsUnknownSourceNode) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, EditorWorkspaceNodeId{999}, PaneKey("scene.hierarchy"),
        EditorWorkspaceNodeId{999}, EditorWorkspaceSplitAxis::LeftRight,
        EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsNonGroupSourceNode) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.viewport, PaneKey("scene.hierarchy"), fixture.viewport,
        EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsUnknownSplitAxis) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.sourceGroup,
        static_cast<EditorWorkspaceSplitAxis>(255), EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsUnknownSplitPlacement) {
    auto fixture = MakePaneTabTransferFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = SplitEditorWorkspacePaneTab(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.sourceGroup,
        EditorWorkspaceSplitAxis::LeftRight, static_cast<EditorWorkspaceSplitPlacement>(255), 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsRatioOutsideOpenUnitInterval) {
    auto fixture = MakePaneTabTransferFixture();
    for (const float ratio : {0.0F, 1.0F, -0.5F, (std::numeric_limits<float>::infinity)(),
                              (std::numeric_limits<float>::quiet_NaN)()}) {
        const auto before = CaptureLayout(fixture.layout);

        auto result = SplitEditorWorkspacePaneTab(
            fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.sourceGroup,
            EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, ratio);

        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_EQ(CaptureLayout(fixture.layout), before);
    }
}

TEST(EditorWorkspacePaneTabSplit, RejectsSourceMissingTreeAttachment) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto orphanGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy, inspector},
                                                .activePane = hierarchy,
                                            });
    EditorWorkspaceLayout layout{.primaryRoot = viewport, .nodes = std::move(nodes)};
    const auto before = CaptureLayout(layout);

    auto result = SplitEditorWorkspacePaneTab(layout, orphanGroup, hierarchy, orphanGroup,
                                              EditorWorkspaceSplitAxis::LeftRight,
                                              EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsSourceWithMultipleTreeAttachments) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy, inspector},
                                                .activePane = hierarchy,
                                            });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = sourceGroup,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{
        .primaryRoot = root,
        .floatingRoots = {FloatingRoot(sourceGroup)},
        .nodes = std::move(nodes),
    };
    const auto before = CaptureLayout(layout);

    auto result = SplitEditorWorkspacePaneTab(layout, sourceGroup, hierarchy, sourceGroup,
                                              EditorWorkspaceSplitAxis::LeftRight,
                                              EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspacePaneTabSplit, RejectsPrimaryRootSourceGroupSplitAgainstItself) {
    EditorWorkspaceNodeArena nodes;
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {hierarchy, inspector},
                                                .activePane = hierarchy,
                                            });
    EditorWorkspaceLayout layout{.primaryRoot = sourceGroup, .nodes = std::move(nodes)};
    const auto before = CaptureLayout(layout);

    auto result = SplitEditorWorkspacePaneTab(layout, sourceGroup, hierarchy, sourceGroup,
                                              EditorWorkspaceSplitAxis::LeftRight,
                                              EditorWorkspaceSplitPlacement::After, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(layout), before);
}

TEST(EditorWorkspaceSplitRatio, UpdatesOnlyTheRequestedBinarySplit) {
    auto fixture = MakeWorkspaceFixture();
    const auto splitNode = fixture.layout.primaryRoot;

    auto result = SetEditorWorkspaceSplitRatio(fixture.layout, splitNode, 0.625F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(BinarySplit(fixture.layout, splitNode).ratio, 0.625F);
    EXPECT_EQ(PaneGroup(fixture.layout, fixture.paneGroup).activePane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspaceSameAxisRun, InsertsPaneAtEachSlotWithoutEmptyingExistingTiles) {
    auto fixture = MakePaneTabTransferFixture();
    const auto hierarchy = PaneKey("scene.hierarchy");

    auto leading = InsertEditorWorkspacePaneIntoSameAxisRun(
        fixture.layout, fixture.sourceGroup, hierarchy, fixture.sourceGroup,
        fixture.destinationGroup, EditorWorkspaceSameAxisRunSlot::Leading,
        EditorWorkspaceSplitAxis::TopBottom, 0.34F, 0.5F);
    ASSERT_TRUE(leading.IsOk()) << leading.GetError().Message();
    const auto& parent = BinarySplit(fixture.layout, fixture.groupSplit);
    EXPECT_EQ(parent.first, leading.Unwrap().paneGroup);
    EXPECT_EQ(parent.axis, EditorWorkspaceSplitAxis::TopBottom);
    EXPECT_FLOAT_EQ(parent.ratio, 0.34F);
    const auto& nested = BinarySplit(fixture.layout, parent.second);
    EXPECT_EQ(nested.first, fixture.sourceGroup);
    EXPECT_EQ(nested.second, fixture.destinationGroup);
    EXPECT_EQ(PaneGroup(fixture.layout, leading.Unwrap().paneGroup).tabs, (std::vector{hierarchy}));
    EXPECT_EQ(PaneGroup(fixture.layout, fixture.sourceGroup).tabs.size(), 2U);
}

TEST(EditorWorkspaceSameAxisRun, InsertsPaneInTheMiddleSlot) {
    auto fixture = MakePaneTabTransferFixture();
    const auto hierarchy = PaneKey("scene.hierarchy");

    auto middle = InsertEditorWorkspacePaneIntoSameAxisRun(
        fixture.layout, fixture.sourceGroup, hierarchy, fixture.sourceGroup,
        fixture.destinationGroup, EditorWorkspaceSameAxisRunSlot::Middle,
        EditorWorkspaceSplitAxis::TopBottom, 0.34F, 0.5F);
    ASSERT_TRUE(middle.IsOk()) << middle.GetError().Message();
    const auto& parent = BinarySplit(fixture.layout, fixture.groupSplit);
    EXPECT_EQ(parent.first, fixture.sourceGroup);
    const auto& nested = BinarySplit(fixture.layout, parent.second);
    EXPECT_EQ(nested.first, middle.Unwrap().paneGroup);
    EXPECT_EQ(nested.second, fixture.destinationGroup);
}

TEST(EditorWorkspaceSameAxisRun, RejectsInsertionThatWouldEmptyAnExistingTile) {
    auto fixture =
        MakePaneTabTransferFixture({PaneKey("scene.hierarchy")}, PaneKey("scene.hierarchy"));
    const auto before = CaptureLayout(fixture.layout);

    auto result = InsertEditorWorkspacePaneIntoSameAxisRun(
        fixture.layout, fixture.sourceGroup, PaneKey("scene.hierarchy"), fixture.sourceGroup,
        fixture.destinationGroup, EditorWorkspaceSameAxisRunSlot::Trailing,
        EditorWorkspaceSplitAxis::TopBottom, 0.34F, 0.5F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspaceBottomStrip, MovesIntactSubtreeBetweenMainWorkAreaAndWorkspaceWidth) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto bottomLeft = AddSinglePaneGroupNode(nodes, PaneKey("scene.assets"));
    const auto bottomRight = AddSinglePaneGroupNode(nodes, PaneKey("scene.console"));
    const auto bottomRoot = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::LeftRight,
                                               .first = bottomLeft,
                                               .second = bottomRight,
                                               .ratio = 0.4F,
                                           });
    const auto bottomParent = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                 .first = viewport,
                                                 .second = bottomRoot,
                                                 .ratio = 0.7F,
                                             });
    const auto inspector = AddSinglePaneGroupNode(nodes, PaneKey("scene.inspector"));
    const auto workspaceRoot = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                  .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                  .first = bottomParent,
                                                  .second = inspector,
                                                  .ratio = 0.8F,
                                              });
    EditorWorkspaceLayout layout{.primaryRoot = workspaceRoot, .nodes = std::move(nodes)};

    ASSERT_TRUE(RelocateEditorWorkspaceBottomStrip(layout, bottomRoot, workspaceRoot).IsOk());
    const auto& fullWidth = BinarySplit(layout, bottomParent);
    EXPECT_EQ(layout.primaryRoot, bottomParent);
    EXPECT_EQ(fullWidth.first, workspaceRoot);
    EXPECT_EQ(fullWidth.second, bottomRoot);
    EXPECT_FLOAT_EQ(fullWidth.ratio, 0.7F);
    const auto& preservedBottom = BinarySplit(layout, bottomRoot);
    EXPECT_EQ(preservedBottom.first, bottomLeft);
    EXPECT_EQ(preservedBottom.second, bottomRight);
    EXPECT_FLOAT_EQ(preservedBottom.ratio, 0.4F);

    ASSERT_TRUE(RelocateEditorWorkspaceBottomStrip(layout, bottomRoot, viewport).IsOk());
    const auto& viewportWidth = BinarySplit(layout, bottomParent);
    EXPECT_EQ(layout.primaryRoot, workspaceRoot);
    EXPECT_EQ(BinarySplit(layout, workspaceRoot).first, bottomParent);
    EXPECT_EQ(viewportWidth.first, viewport);
    EXPECT_EQ(viewportWidth.second, bottomRoot);
    EXPECT_FLOAT_EQ(viewportWidth.ratio, 0.7F);
    EXPECT_EQ(BinarySplit(layout, bottomRoot).first, bottomLeft);
    EXPECT_EQ(BinarySplit(layout, bottomRoot).second, bottomRight);
}

TEST(EditorWorkspaceBottomStrip, RejectsAParentThatIsNotBottomAligned) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto bottom = AddSinglePaneGroupNode(nodes, PaneKey("scene.console"));
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = bottom,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    EXPECT_TRUE(RelocateEditorWorkspaceBottomStrip(layout, bottom, viewport).IsErr());
}

TEST(EditorWorkspacePaneGroupSplit, RelocatesTheIntactGroupBesideTheTarget) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {console, output},
                                                .activePane = output,
                                            });
    const auto inspector = AddSinglePaneGroupNode(nodes, PaneKey("scene.inspector"));
    const auto bottom = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::TopBottom,
                                           .first = viewport,
                                           .second = sourceGroup,
                                           .ratio = 0.7F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = bottom,
                                         .second = inspector,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = SplitEditorWorkspacePaneGroup(layout, sourceGroup, inspector,
                                                EditorWorkspaceSplitAxis::LeftRight,
                                                EditorWorkspaceSplitPlacement::Before, 0.5F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().paneGroup, sourceGroup);
    const auto& group = PaneGroup(layout, sourceGroup);
    EXPECT_EQ(group.tabs, (std::vector{console, output}));
    EXPECT_EQ(group.activePane, output);
    EXPECT_EQ(result.Unwrap().split, bottom);
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
}

TEST(EditorWorkspacePaneGroupSplit, WrapsTheDetachedSiblingWithoutLeavingAnOrphan) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {console, output},
                                                .activePane = output,
                                            });
    const auto inspector = AddSinglePaneGroupNode(nodes, PaneKey("scene.inspector"));
    const auto bottom = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::TopBottom,
                                           .first = viewport,
                                           .second = sourceGroup,
                                           .ratio = 0.7F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = bottom,
                                         .second = inspector,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = SplitEditorWorkspacePaneGroup(layout, sourceGroup, viewport,
                                                EditorWorkspaceSplitAxis::LeftRight,
                                                EditorWorkspaceSplitPlacement::Before, 0.5F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().split, bottom);
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
}

TEST(EditorWorkspacePaneGroupSplit, PreservesViewportWhenBottomGroupMovesToItsRight) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {PaneKey("scene.console"),
                                                         PaneKey("scene.output")},
                                                .activePane = PaneKey("scene.output"),
                                            });
    const auto mainWorkArea = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                 .first = viewport,
                                                 .second = sourceGroup,
                                                 .ratio = 0.7F,
                                             });
    const auto hierarchy = AddSinglePaneGroupNode(nodes, PaneKey("scene.hierarchy"));
    const auto inspector = AddSinglePaneGroupNode(nodes, PaneKey("scene.inspector"));
    const auto panelColumn = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = hierarchy,
                                                .second = inspector,
                                                .ratio = 0.5F,
                                            });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = mainWorkArea,
                                         .second = panelColumn,
                                         .ratio = 0.8F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = SplitEditorWorkspacePaneGroup(layout, sourceGroup, viewport,
                                                EditorWorkspaceSplitAxis::LeftRight,
                                                EditorWorkspaceSplitPlacement::After, 0.7F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_EQ(result.Unwrap().split, mainWorkArea);
    ASSERT_EQ(BinarySplit(layout, mainWorkArea).first, viewport);
    ASSERT_EQ(BinarySplit(layout, mainWorkArea).second, sourceGroup);

    const std::array preservedRoots{mainWorkArea};
    auto normalized = NormalizeEditorWorkspaceLayout(layout, preservedRoots);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    const auto normalizedMainWorkArea = normalized.Unwrap().Resolve(mainWorkArea);
    const auto normalizedViewport = normalized.Unwrap().Resolve(viewport);
    ASSERT_TRUE(normalizedMainWorkArea.IsOk());
    ASSERT_TRUE(normalizedViewport.IsOk());
    auto contains = EditorWorkspaceSubtreeContainsNode(
        layout, normalizedMainWorkArea.Unwrap(), normalizedViewport.Unwrap());
    ASSERT_TRUE(contains.IsOk());
    EXPECT_TRUE(contains.Unwrap());
}

TEST(EditorWorkspacePaneGroupSplit, WrapsThePrimaryRootWithoutLeavingAnOrphan) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output");
    const auto sourceGroup = AddNode(nodes, EditorWorkspacePaneGroup{
                                                .tabs = {console, output},
                                                .activePane = output,
                                            });
    const auto inspector = AddSinglePaneGroupNode(nodes, PaneKey("scene.inspector"));
    const auto bottom = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::TopBottom,
                                           .first = viewport,
                                           .second = sourceGroup,
                                           .ratio = 0.7F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = bottom,
                                         .second = inspector,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = SplitEditorWorkspacePaneGroup(layout, sourceGroup, root,
                                                EditorWorkspaceSplitAxis::LeftRight,
                                                EditorWorkspaceSplitPlacement::Before, 0.5F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(layout.primaryRoot, bottom);
    auto normalized = NormalizeEditorWorkspaceLayout(layout);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
}

} // namespace
