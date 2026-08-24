#include "editor-app/app/workspace/editor_workspace_state.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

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

[[nodiscard]] auto MakeDescriptor(std::string_view stableKey) -> EditorPaneDescriptor {
    return {
        .stableKey = EditorPaneStableKey{.value = std::string(stableKey)},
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

[[nodiscard]] auto PaneKey(std::string_view value) -> EditorPaneStableKey {
    return EditorPaneStableKey{.value = std::string(value)};
}

[[nodiscard]] auto FloatingRoot(EditorWorkspaceNodeId root) -> EditorWorkspaceFloatingRoot {
    return {.root = root,
            .logicalRect = {.x = 100.0F, .y = 100.0F, .width = 640.0F, .height = 480.0F}};
}

[[nodiscard]] auto MakeValidLayout() -> EditorWorkspaceLayout {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = group,
                                         .ratio = 0.7F,
                                     });
    return {.primaryRoot = root, .nodes = std::move(nodes)};
}

TEST(EditorWorkspaceLayoutValidation, AcceptsBinaryProductTree) {
    auto registry = FreezeRegistry({"scene.hierarchy"});

    auto result = ValidateEditorWorkspaceLayout(MakeValidLayout(), registry);

    EXPECT_TRUE(result.IsOk());
}

TEST(EditorWorkspaceLayoutValidation, AcceptsPaneOnlyFloatingRoot) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto floating =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    EditorWorkspaceLayout layout{
        .primaryRoot = viewport,
        .floatingRoots = {FloatingRoot(floating)},
        .nodes = std::move(nodes),
    };

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    EXPECT_TRUE(result.IsOk());
}

TEST(EditorWorkspaceLayoutValidation, RejectsMissingPrimaryRoot) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceLayout layout;

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsMissingChild) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = EditorWorkspaceNodeId{999},
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsSameChildOnBothSplitSides) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = viewport,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsCycle) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = EditorWorkspaceNodeId{2},
                                         .second = EditorWorkspaceNodeId{3},
                                         .ratio = 0.5F,
                                     });
    [[maybe_unused]] const auto cycleBranch =
        AddNode(nodes, EditorWorkspaceBinarySplit{
                           .axis = EditorWorkspaceSplitAxis::TopBottom,
                           .first = root,
                           .second = EditorWorkspaceNodeId{4},
                           .ratio = 0.5F,
                       });
    [[maybe_unused]] const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    [[maybe_unused]] const auto group =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsSharedSubtree) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto sharedGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto left = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = sharedGroup,
                                         .ratio = 0.5F,
                                     });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = left,
                                         .second = sharedGroup,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsOrphanNode) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    [[maybe_unused]] const auto orphan =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    EditorWorkspaceLayout layout{.primaryRoot = viewport, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsMissingViewport) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    EditorWorkspaceLayout layout{.primaryRoot = group, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsMultipleViewports) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto firstViewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto secondViewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = firstViewport,
                                         .second = secondViewport,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportInFloatingRoot) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto primaryViewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto floatingViewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    EditorWorkspaceLayout layout{
        .primaryRoot = primaryViewport,
        .floatingRoots = {FloatingRoot(floatingViewport)},
        .nodes = std::move(nodes),
    };

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsEmptyPaneGroup) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto emptyGroup = AddNode(nodes, EditorWorkspacePaneGroup{});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = emptyGroup,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsActivePaneOutsideGroup) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group = AddNode(nodes, EditorWorkspacePaneGroup{
                                          .tabs = {hierarchy},
                                          .activePane = PaneKey("scene.inspector"),
                                      });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = group,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsDuplicatePaneWithinGroup) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group = AddNode(nodes, EditorWorkspacePaneGroup{
                                          .tabs = {hierarchy, hierarchy},
                                          .activePane = hierarchy,
                                      });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = group,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsUnregisteredPane) {
    auto registry = FreezeRegistry({});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = group,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsPaneAcrossGroups) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto firstGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto secondGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto inner = AddNode(nodes, EditorWorkspaceBinarySplit{
                                          .axis = EditorWorkspaceSplitAxis::TopBottom,
                                          .first = viewport,
                                          .second = firstGroup,
                                          .ratio = 0.5F,
                                      });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = inner,
                                         .second = secondGroup,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsUnknownSplitAxis) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto group =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = static_cast<EditorWorkspaceSplitAxis>(9),
                                         .first = viewport,
                                         .second = group,
                                         .ratio = 0.5F,
                                     });
    EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

    auto result = ValidateEditorWorkspaceLayout(layout, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidSplitRatio) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    const std::array<float, 4> invalidRatios{
        0.0F,
        1.0F,
        (std::numeric_limits<float>::infinity)(),
        (std::numeric_limits<float>::quiet_NaN)(),
    };

    for (std::size_t index = 0; index < invalidRatios.size(); ++index) {
        EditorWorkspaceNodeArena nodes;
        const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
        const auto hierarchy = PaneKey("scene.hierarchy");
        const auto group =
            AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
        const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                             .axis = EditorWorkspaceSplitAxis::LeftRight,
                                             .first = viewport,
                                             .second = group,
                                             .ratio = invalidRatios[index],
                                         });
        EditorWorkspaceLayout layout{.primaryRoot = root, .nodes = std::move(nodes)};

        auto result = ValidateEditorWorkspaceLayout(layout, registry);

        ASSERT_TRUE(result.IsErr()) << "invalid ratio index " << index;
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData)
            << "invalid ratio index " << index;
    }
}

} // namespace
