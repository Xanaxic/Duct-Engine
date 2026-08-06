#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/dgui/dgui_dock_topology.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace duct::dgui;

static_assert(!std::is_convertible_v<DguiDockHostId, DguiDockPaneId>);
static_assert(!std::is_convertible_v<DguiDockPaneId, DguiDockSemanticNodeId>);
static_assert(std::is_move_constructible_v<DguiDockHostScope>);
static_assert(!std::is_copy_constructible_v<DguiDockHostScope>);
static_assert(std::is_move_constructible_v<DguiDockPaneScope>);
static_assert(!std::is_copy_constructible_v<DguiDockPaneScope>);

constexpr auto HostId(std::uint64_t value) -> DguiDockHostId {
    return DguiDockHostId{value};
}

constexpr auto PaneId(std::uint64_t value) -> DguiDockPaneId {
    return DguiDockPaneId{value};
}

constexpr auto NodeId(std::uint64_t value) -> DguiDockSemanticNodeId {
    return DguiDockSemanticNodeId{value};
}

auto Leaf(std::uint64_t id, std::vector<DguiDockPaneId> tabs, std::optional<DguiDockPaneId> active,
          bool persistent = false) -> DguiDockSemanticNode {
    return DguiDockSemanticNode{
        .id = NodeId(id),
        .content = DguiDockLeafNode{.tabs = std::move(tabs),
                                    .activeTab = active,
                                    .persistent = persistent},
    };
}

auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked,
          bool rawFloating = false) -> DguiDockPaneTopology {
    return DguiDockPaneTopology{
        .id = PaneId(id),
        .semanticNode =
            node.has_value() ? std::optional<DguiDockSemanticNodeId>{NodeId(*node)} : std::nullopt,
        .docked = docked,
        .rawFloating = rawFloating,
    };
}

auto HasEvent(const std::vector<DguiDockTopologyEvent>& events, DguiDockTopologyEventKind kind)
    -> bool {
    for (const auto& event : events) {
        if (event.kind == kind) {
            return true;
        }
    }
    return false;
}

TEST(DguiDockRuntime, PublicPaneResultUsesTypedGeometryAndViewportIdentity) {
    const DguiDockPaneResult result{};

    EXPECT_FALSE(result.visible);
    EXPECT_FALSE(result.focused);
    EXPECT_FALSE(result.hovered);
    EXPECT_FALSE(result.docked);
    EXPECT_FALSE(result.rawFloating);
    EXPECT_FLOAT_EQ(result.contentRect.Width(), 0.0F);
    EXPECT_FALSE(result.platformViewport.IsValid());
    EXPECT_FLOAT_EQ(result.dpiScale, 1.0F);
}

TEST(DguiDockRuntime, ExtractsPaneReorderAndActiveTabEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(101), PaneId(102)}, PaneId(101))},
        .panes = {Pane(101, 10, true), Pane(102, 10, true)},
    };
    const DguiDockTopologySnapshot after{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(102), PaneId(101)}, PaneId(102))},
        .panes = {Pane(101, 10, true), Pane(102, 10, true)},
    };

    auto events = DiffDguiDockTopology(before, after);

    ASSERT_TRUE(events.IsOk()) << events.GetError().Message();
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::PaneTabReordered));
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::ActiveTabChanged));
}

TEST(DguiDockRuntime, ExtractsDockUndockAndRawFloatingEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(101)}, PaneId(101))},
        .panes = {Pane(101, 10, true)},
    };
    const DguiDockTopologySnapshot floating{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {}, std::nullopt)},
        .panes = {Pane(101, 10, false, true)},
    };

    auto undocked = DiffDguiDockTopology(before, floating);
    auto docked = DiffDguiDockTopology(floating, before);

    ASSERT_TRUE(undocked.IsOk()) << undocked.GetError().Message();
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DguiDockTopologyEventKind::PaneUndocked));
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DguiDockTopologyEventKind::PaneBecameRawFloating));
    ASSERT_TRUE(docked.IsOk()) << docked.GetError().Message();
    EXPECT_TRUE(HasEvent(docked.Unwrap(), DguiDockTopologyEventKind::PaneDocked));
}

TEST(DguiDockRuntime, ExtractsNodeCollapseAndHostEmptyEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {DguiDockSemanticNode{.id = NodeId(10),
                                       .content =
                                           DguiDockSplitNode{.axis = DguiDockSplitAxis::Horizontal,
                                                             .firstChild = NodeId(11),
                                                             .secondChild = NodeId(12),
                                                             .splitRatio = 0.5F}},
                  Leaf(11, {PaneId(101)}, PaneId(101)), Leaf(12, {}, std::nullopt, true)},
        .panes = {Pane(101, 11, true)},
    };
    const DguiDockTopologySnapshot after{
        .host = HostId(1),
        .root = NodeId(12),
        .nodes = {Leaf(12, {}, std::nullopt, true)},
    };

    auto events = DiffDguiDockTopology(before, after);

    ASSERT_TRUE(events.IsOk()) << events.GetError().Message();
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::DockNodeCollapsed));
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::HostBecameEmpty));
}

} // namespace
