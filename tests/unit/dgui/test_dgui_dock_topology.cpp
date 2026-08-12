#include "engine/ui/dgui/dgui_dock_topology.h"

#include <gtest/gtest.h>

#include <initializer_list>
#include <optional>
#include <variant>
#include <vector>

namespace {

using namespace duct::dgui;

constexpr auto HostId(std::uint64_t value) -> DguiDockHostId {
    return DguiDockHostId{value};
}

constexpr auto PaneId(std::uint64_t value) -> DguiDockPaneId {
    return DguiDockPaneId{value};
}

constexpr auto NodeId(std::uint64_t value) -> DguiDockSemanticNodeId {
    return DguiDockSemanticNodeId{value};
}

auto Leaf(std::uint64_t id, std::initializer_list<std::uint64_t> tabs,
          std::optional<std::uint64_t> active, bool persistent = false) -> DguiDockSemanticNode {
    DguiDockLeafNode leaf{.persistent = persistent};
    for (const auto tab : tabs) {
        leaf.tabs.push_back(PaneId(tab));
    }
    if (active.has_value()) {
        leaf.activeTab = PaneId(*active);
    }
    return DguiDockSemanticNode{.id = NodeId(id), .content = std::move(leaf)};
}

auto Split(std::uint64_t id, std::uint64_t first, std::uint64_t second, float ratio = 0.5F)
    -> DguiDockSemanticNode {
    return DguiDockSemanticNode{
        .id = NodeId(id),
        .content = DguiDockSplitNode{.axis = DguiDockSplitAxis::Horizontal,
                                     .firstChild = NodeId(first),
                                     .secondChild = NodeId(second),
                                     .splitRatio = ratio},
    };
}

auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked = true,
          bool rawFloating = false) -> DguiDockPaneTopology {
    return DguiDockPaneTopology{
        .id = PaneId(id),
        .semanticNode =
            node.has_value() ? std::optional<DguiDockSemanticNodeId>{NodeId(*node)} : std::nullopt,
        .docked = docked,
        .rawFloating = rawFloating,
    };
}

auto FindNode(const DguiDockTopologySnapshot& snapshot, DguiDockSemanticNodeId id)
    -> const DguiDockSemanticNode* {
    for (const auto& node : snapshot.nodes) {
        if (node.id == id) {
            return &node;
        }
    }
    return nullptr;
}

TEST(DguiDockTopology, RejectsDuplicatePaneIds) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {101}, 101)},
        .panes = {Pane(101, 10), Pane(101, 10)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, RejectsPaneWithMissingSemanticNode) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {}, std::nullopt)},
        .panes = {Pane(101, 999)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, RejectsPaneAnchoredToSplitNode) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Leaf(11, {}, std::nullopt), Leaf(12, {}, std::nullopt)},
        .panes = {Pane(101, 10, false, true)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, RejectsMultiplePersistentCentralLeaves) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Leaf(11, {}, std::nullopt, true),
                  Leaf(12, {}, std::nullopt, true)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, RejectsInvalidSplitRatio) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12, 1.0F), Leaf(11, {}, std::nullopt), Leaf(12, {}, std::nullopt)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, RejectsCycles) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Split(11, 10, 13), Leaf(12, {}, std::nullopt),
                  Leaf(13, {}, std::nullopt)},
    };

    const auto validation = ValidateDguiDockTopology(snapshot);

    EXPECT_TRUE(validation.IsErr());
}

TEST(DguiDockTopology, CanonicalizationDeletesNonPersistentEmptyRootLeaf) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {}, std::nullopt)},
    };

    auto canonical = CanonicalizeDguiDockTopology(snapshot);

    ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    EXPECT_FALSE(canonical.Unwrap().root.has_value());
    EXPECT_TRUE(canonical.Unwrap().nodes.empty());
}

TEST(DguiDockTopology, CanonicalizationRecursivelyCollapsesSingleChildSplits) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Split(11, 13, 14), Leaf(12, {}, std::nullopt),
                  Leaf(13, {}, std::nullopt), Leaf(14, {101}, 101)},
        .panes = {Pane(101, 14)},
    };

    auto canonical = CanonicalizeDguiDockTopology(snapshot);

    ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    ASSERT_EQ(canonical.Unwrap().root, NodeId(14));
    ASSERT_EQ(canonical.Unwrap().nodes.size(), 1U);
    EXPECT_EQ(canonical.Unwrap().nodes.front().id, NodeId(14));
    ASSERT_EQ(canonical.Unwrap().panes.size(), 1U);
    EXPECT_EQ(canonical.Unwrap().panes.front().id, PaneId(101));
    EXPECT_EQ(canonical.Unwrap().panes.front().semanticNode, NodeId(14));
}

TEST(DguiDockTopology, CanonicalizationPreservesPersistentEmptyCentralLeaf) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Leaf(11, {}, std::nullopt), Leaf(12, {}, std::nullopt, true)},
    };

    auto canonical = CanonicalizeDguiDockTopology(snapshot);

    ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    ASSERT_EQ(canonical.Unwrap().root, NodeId(12));
    ASSERT_EQ(canonical.Unwrap().nodes.size(), 1U);
    const auto* leaf = std::get_if<DguiDockLeafNode>(&canonical.Unwrap().nodes.front().content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_TRUE(leaf->persistent);
    EXPECT_TRUE(leaf->tabs.empty());
}

TEST(DguiDockTopology, DeletesNormalEmptyRootLeaf) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {101}, 101)},
        .panes = {Pane(101, 10)},
    };

    auto removed = RemoveDguiDockPane(snapshot, PaneId(101));

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    EXPECT_FALSE(removed.Unwrap().next.root.has_value());
    EXPECT_TRUE(removed.Unwrap().next.nodes.empty());
}

TEST(DguiDockTopology, CollapsesSplitWithOneRemainingChild) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Leaf(11, {101}, 101), Leaf(12, {102}, 102)},
        .panes = {Pane(101, 11), Pane(102, 12)},
    };

    auto removed = RemoveDguiDockPane(snapshot, PaneId(101));

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    const auto& next = removed.Unwrap().next;
    ASSERT_TRUE(next.root.has_value());
    EXPECT_EQ(*next.root, NodeId(12));
    EXPECT_EQ(FindNode(next, NodeId(10)), nullptr);
    EXPECT_EQ(FindNode(next, NodeId(11)), nullptr);
    EXPECT_NE(FindNode(next, NodeId(12)), nullptr);
}

TEST(DguiDockTopology, PreservesPersistentCentralLeafWhenEmpty) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Split(10, 11, 12), Leaf(11, {101}, 101), Leaf(12, {102}, 102, true)},
        .panes = {Pane(101, 11), Pane(102, 12)},
    };

    auto removed = RemoveDguiDockPane(snapshot, PaneId(102));

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    const auto& next = removed.Unwrap().next;
    EXPECT_EQ(next.root, NodeId(10));
    const auto* central = FindNode(next, NodeId(12));
    ASSERT_NE(central, nullptr);
    const auto* leaf = std::get_if<DguiDockLeafNode>(&central->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_TRUE(leaf->persistent);
    EXPECT_TRUE(leaf->tabs.empty());
    EXPECT_FALSE(leaf->activeTab.has_value());
}

TEST(DguiDockTopology, RemovingOneTabDoesNotDeleteItsLeaf) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {101, 102}, 101)},
        .panes = {Pane(101, 10), Pane(102, 10)},
    };

    auto removed = RemoveDguiDockPane(snapshot, PaneId(101));

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    const auto* node = FindNode(removed.Unwrap().next, NodeId(10));
    ASSERT_NE(node, nullptr);
    const auto* leaf = std::get_if<DguiDockLeafNode>(&node->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{PaneId(102)}));
    EXPECT_EQ(leaf->activeTab, PaneId(102));
}

TEST(DguiDockTopology, InsertsPaneAsActiveTabBesideStableSibling) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {101, 102}, 101)},
        .panes = {Pane(101, 10), Pane(102, 10)},
    };

    auto inserted =
        InsertDguiDockPaneRelative(snapshot, {.pane = PaneId(103),
                                              .sibling = PaneId(102),
                                              .placement = DguiDockTabInsertion{.tabIndex = 1}});

    ASSERT_TRUE(inserted.IsOk()) << inserted.GetError().Message();
    const auto* node = FindNode(inserted.Unwrap().next, NodeId(10));
    ASSERT_NE(node, nullptr);
    const auto* leaf = std::get_if<DguiDockLeafNode>(&node->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{PaneId(101), PaneId(103), PaneId(102)}));
    EXPECT_EQ(leaf->activeTab, PaneId(103));
}

TEST(DguiDockTopology, WrapsSiblingLeafWithRelativeSplit) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(12),
        .nodes = {Leaf(12, {102}, 102)},
        .panes = {Pane(102, 12)},
    };

    auto inserted = InsertDguiDockPaneRelative(
        snapshot, {.pane = PaneId(101),
                   .sibling = PaneId(102),
                   .placement = DguiDockSplitInsertion{.paneNode = NodeId(11),
                                                       .splitNode = NodeId(10),
                                                       .axis = DguiDockSplitAxis::Vertical,
                                                       .placement = DguiDockSplitPlacement::Before,
                                                       .paneRatio = 0.63F}});

    ASSERT_TRUE(inserted.IsOk()) << inserted.GetError().Message();
    EXPECT_EQ(inserted.Unwrap().next.root, NodeId(10));
    const auto* root = FindNode(inserted.Unwrap().next, NodeId(10));
    ASSERT_NE(root, nullptr);
    const auto* split = std::get_if<DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->axis, DguiDockSplitAxis::Vertical);
    EXPECT_EQ(split->firstChild, NodeId(11));
    EXPECT_EQ(split->secondChild, NodeId(12));
    EXPECT_FLOAT_EQ(split->splitRatio, 0.63F);
}

TEST(DguiDockTopology, ClassifiesHostWithoutPanesAsEmpty) {
    const DguiDockTopologySnapshot snapshot{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {}, std::nullopt, true)},
    };

    EXPECT_EQ(ClassifyDguiDockHost(snapshot), DguiDockHostClassification::Empty);
}

} // namespace
