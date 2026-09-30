#pragma once

#include "tests/shared/ui_draw_test_support.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/dgui/dgui_dock_topology.h"

#include <gtest/gtest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::dgui::test_support {

struct NativeDockFixture : duct::tests::ui_draw::Context {
    NativeDockFixture() { ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable; }
};

inline void BeginNativeDockWindow(float width = 800.0F, float height = 600.0F) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2{width, height}, ImGuiCond_Always);
    ImGui::Begin("DGUI typed dock runtime", nullptr,
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse);
}

inline void EndNativeDockWindow() {
    ImGui::End();
    ImGui::Render();
}

constexpr auto HostId(std::uint64_t value) -> DockHostId {
    return DockHostId{value};
}
constexpr auto PaneId(std::uint64_t value) -> DockPaneId {
    return DockPaneId{value};
}
constexpr auto NodeId(std::uint64_t value) -> DockSemanticNodeId {
    return DockSemanticNodeId{value};
}

inline auto Leaf(std::uint64_t id, std::vector<DockPaneId> tabs, std::optional<DockPaneId> active,
                 bool persistent = false) -> DockSemanticNode {
    return {.id = NodeId(id),
            .content = DockLeafNode{
                .tabs = std::move(tabs), .activeTab = active, .persistent = persistent}};
}

inline auto Split(std::uint64_t id, DockSemanticNodeId first, DockSemanticNodeId second,
                  float ratio, DockSplitAxis axis = DockSplitAxis::Vertical) -> DockSemanticNode {
    return {.id = NodeId(id),
            .content = DockSplitNode{
                .axis = axis, .firstChild = first, .secondChild = second, .splitRatio = ratio}};
}

inline auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked,
                 bool rawFloating = false) -> DockPaneTopology {
    return {.id = PaneId(id),
            .semanticNode =
                node.has_value() ? std::optional<DockSemanticNodeId>{NodeId(*node)} : std::nullopt,
            .docked = docked,
            .rawFloating = rawFloating};
}

inline auto SinglePaneTopology(DockHostId host, DockPaneId pane, DockSemanticNodeId node)
    -> DockTopologySnapshot {
    return {.host = host,
            .root = node,
            .nodes = {Leaf(node.Value(), {pane}, pane, true)},
            .panes = {Pane(pane.Value(), node.Value(), true)}};
}

inline auto SubmitPane(DockRuntime& runtime, const Context& context, DockHostId host,
                       DockPaneId pane, DockSemanticNodeId node, std::string_view title,
                       std::string_view stableId) -> Result<DockPaneResult> {
    DUCT_TRY_ASSIGN(auto scope, runtime.BeginPane(context, {.host = host,
                                                            .id = pane,
                                                            .semanticNode = node,
                                                            .title = title,
                                                            .stableWindowId = stableId}));
    return scope.End();
}

inline auto HasEvent(const std::vector<DockTopologyEvent>& events, DockTopologyEventKind kind)
    -> bool {
    return std::ranges::find(events, kind, &DockTopologyEvent::kind) != events.end();
}

} // namespace duct::dgui::test_support
