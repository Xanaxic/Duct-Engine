#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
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
            EditorPaneSizeContract{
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

struct WorkspaceFixture {
    EditorWorkspaceLayout layout;
    EditorWorkspaceNodeId viewport;
    EditorWorkspaceNodeId paneGroup;
};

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
    std::vector<std::uint32_t> floatingRoots;
    std::vector<WorkspaceNodeSnapshot> nodes;

    friend auto operator==(const WorkspaceLayoutSnapshot&, const WorkspaceLayoutSnapshot&)
        -> bool = default;
};

[[nodiscard]] auto CaptureLayout(const EditorWorkspaceLayout& layout) -> WorkspaceLayoutSnapshot {
    WorkspaceLayoutSnapshot snapshot{.primaryRoot = layout.primaryRoot.Value()};
    for (const auto root : layout.floatingRoots) {
        snapshot.floatingRoots.push_back(root.Value());
    }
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

TEST(EditorWorkspacePaneTabActivation, SelectsPaneWithoutChangingTabOrder) {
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

TEST(EditorWorkspacePaneTabActivation, RejectsPaneOutsideGroupWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        ActivateEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup, PaneKey("scene.console"));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabActivation, RejectsNonGroupNodeWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = ActivateEditorWorkspacePaneTab(fixture.layout, fixture.viewport,
                                                 PaneKey("scene.inspector"));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabActivation, RejectsUnknownGroupWithoutChangingLayout) {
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

TEST(EditorWorkspacePaneTabMovement, RejectsUnknownPaneWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result =
        MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup, PaneKey("scene.console"), 1U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsDestinationOutsideGroupWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.paneGroup,
                                             PaneKey("scene.inspector"), 3U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsUnknownGroupWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, EditorWorkspaceNodeId{999},
                                             PaneKey("scene.inspector"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

TEST(EditorWorkspacePaneTabMovement, RejectsNonGroupNodeWithoutChangingLayout) {
    auto fixture = MakeWorkspaceFixture();
    const auto before = CaptureLayout(fixture.layout);

    auto result = MoveEditorWorkspacePaneTab(fixture.layout, fixture.viewport,
                                             PaneKey("scene.inspector"), 0U);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(CaptureLayout(fixture.layout), before);
}

} // namespace
