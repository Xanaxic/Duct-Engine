#include "editor_workspace_presets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

struct PresetShape {
    dgui::DguiDockSemanticNodeId root;
    std::optional<dgui::DguiDockSemanticNodeId> firstLeaf{};
    std::optional<dgui::DguiDockSemanticNodeId> secondLeaf{};
    dgui::DguiDockSplitAxis splitAxis = dgui::DguiDockSplitAxis::Vertical;
    float splitRatio = 0.5F;
};

[[nodiscard]] constexpr auto IsValid(EditorWorkspaceKind kind) noexcept -> bool {
    return kind >= EditorWorkspaceKind::Scene && kind <= EditorWorkspaceKind::Profiler;
}

[[nodiscard]] auto Shape(EditorWorkspaceKind workspace, EditorDockRegion region)
    -> Result<PresetShape> {
    using enum EditorDockRegion;
    using enum EditorWorkspaceKind;
    switch (workspace) {
    case Scene:
        switch (region) {
        case Documents:
            return Result<PresetShape>::Ok({.root = scene_preset_nodes::Documents});
        case Panels:
            return Result<PresetShape>::Ok({.root = scene_preset_nodes::Panels,
                                            .firstLeaf = scene_preset_nodes::Hierarchy,
                                            .secondLeaf = scene_preset_nodes::Inspector,
                                            .splitRatio = 0.42F});
        case Utilities:
            return Result<PresetShape>::Ok({.root = scene_preset_nodes::Utilities});
        }
        break;
    case Materials:
        switch (region) {
        case Documents:
            return Result<PresetShape>::Ok({.root = materials_preset_nodes::Documents});
        case Panels:
            return Result<PresetShape>::Ok({.root = materials_preset_nodes::Panels,
                                            .firstLeaf = materials_preset_nodes::Parameters,
                                            .secondLeaf = materials_preset_nodes::Inspector,
                                            .splitRatio = 0.55F});
        case Utilities:
            return Result<PresetShape>::Ok({.root = materials_preset_nodes::Utilities});
        }
        break;
    case Animation:
        switch (region) {
        case Documents:
            return Result<PresetShape>::Ok({.root = animation_preset_nodes::Documents,
                                            .firstLeaf = animation_preset_nodes::RigPreview,
                                            .secondLeaf = animation_preset_nodes::TimelineDocuments,
                                            .splitRatio = 0.42F});
        case Panels:
            return Result<PresetShape>::Ok({.root = animation_preset_nodes::Panels,
                                            .firstLeaf = animation_preset_nodes::Tracks,
                                            .secondLeaf = animation_preset_nodes::Inspector,
                                            .splitRatio = 0.58F});
        case Utilities:
            return Result<PresetShape>::Ok({.root = animation_preset_nodes::Utilities});
        }
        break;
    case Profiler:
        switch (region) {
        case Documents:
            return Result<PresetShape>::Ok({.root = profiler_preset_nodes::Documents,
                                            .firstLeaf = profiler_preset_nodes::FrameGraph,
                                            .secondLeaf = profiler_preset_nodes::ThreadTimeline,
                                            .splitRatio = 0.34F});
        case Panels:
            return Result<PresetShape>::Ok({.root = profiler_preset_nodes::Panels,
                                            .firstLeaf = profiler_preset_nodes::Hotspots,
                                            .secondLeaf = profiler_preset_nodes::Inspector,
                                            .splitRatio = 0.62F});
        case Utilities:
            return Result<PresetShape>::Ok({.root = profiler_preset_nodes::Utilities});
        }
        break;
    }
    return InvalidData<PresetShape>("Workspace preset kind or region is invalid");
}

[[nodiscard]] auto Leaf(dgui::DguiDockSemanticNodeId id, std::vector<dgui::DguiDockPaneId> tabs,
                        bool persistent) -> dgui::DguiDockSemanticNode {
    const auto active =
        tabs.empty() ? std::nullopt : std::optional<dgui::DguiDockPaneId>{tabs.front()};
    return {.id = id,
            .content = dgui::DguiDockLeafNode{
                .tabs = std::move(tabs), .activeTab = active, .persistent = persistent}};
}

[[nodiscard]] auto Split(const PresetShape& shape) -> dgui::DguiDockSemanticNode {
    return {.id = shape.root,
            .content = dgui::DguiDockSplitNode{.axis = shape.splitAxis,
                                               .firstChild = *shape.firstLeaf,
                                               .secondChild = *shape.secondLeaf,
                                               .splitRatio = shape.splitRatio}};
}

struct OrderedPane {
    const EditorPaneInstanceState* state = nullptr;
    std::size_t tabIndex = 0;
};

} // namespace

auto BuildEditorWorkspaceRegionPreset(const EditorPaneCatalog& catalog,
                                      const EditorWorkspaceRegionPresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    if (!IsValid(request.workspaceKind) || !IsValidEditorDockRegion(request.region) ||
        !request.dockHost.IsValid()) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Workspace region preset requires a valid workspace, region, and host");
    }

    DUCT_TRY_ASSIGN(auto shape, Shape(request.workspaceKind, request.region));
    std::unordered_map<dgui::DguiDockSemanticNodeId, std::vector<OrderedPane>> groups;
    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::optional<EditorWorkspaceInstanceId> workspace;

    for (const auto& pane : request.panes) {
        DUCT_TRY_ASSIGN(auto definition, catalog.Definition(pane.kind));
        DUCT_TRY_ASSIGN(auto supports, catalog.SupportsWorkspace(pane.kind, request.workspaceKind));
        if (!pane.id.IsValid() || !pane.workspace.IsValid() || !pane.dockPane.IsValid() ||
            pane.workspaceKind != request.workspaceKind || !supports ||
            !paneIds.insert(pane.id).second || !dockPaneIds.insert(pane.dockPane).second ||
            (workspace.has_value() && *workspace != pane.workspace) ||
            pane.windowHost.has_value() != pane.dockHost.has_value() ||
            pane.open != pane.dockHost.has_value()) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Workspace preset pane identity or ownership is inconsistent");
        }
        workspace = pane.workspace;
        if (definition.get().region != request.region) {
            continue;
        }
        if (!pane.open) {
            continue;
        }
        if (pane.dockHost != request.dockHost) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Open workspace pane is bound to the wrong region host");
        }
        DUCT_TRY_ASSIGN(auto placement, catalog.Placement(pane.kind, request.workspaceKind));
        const bool validLeaf = placement.semanticNode == shape.root ||
                               placement.semanticNode == shape.firstLeaf ||
                               placement.semanticNode == shape.secondLeaf;
        if (!validLeaf || (shape.firstLeaf.has_value() && placement.semanticNode == shape.root)) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Pane catalog placement is outside its region preset tree");
        }
        groups[placement.semanticNode].push_back({.state = &pane, .tabIndex = placement.tabIndex});
    }

    for (auto& [node, panes] : groups) {
        static_cast<void>(node);
        std::ranges::sort(panes, [](const OrderedPane& left, const OrderedPane& right) {
            if (left.tabIndex != right.tabIndex) {
                return left.tabIndex < right.tabIndex;
            }
            return left.state->id.Value() < right.state->id.Value();
        });
    }

    const auto tabsFor = [&](dgui::DguiDockSemanticNodeId node) {
        std::vector<dgui::DguiDockPaneId> tabs;
        if (const auto found = groups.find(node); found != groups.end()) {
            tabs.reserve(found->second.size());
            for (const auto& pane : found->second) {
                tabs.push_back(pane.state->dockPane);
            }
        }
        return tabs;
    };

    dgui::DguiDockTopologySnapshot topology{.host = request.dockHost, .root = shape.root};
    if (shape.firstLeaf.has_value()) {
        topology.nodes.push_back(Split(shape));
        topology.nodes.push_back(Leaf(*shape.firstLeaf, tabsFor(*shape.firstLeaf),
                                      request.region == EditorDockRegion::Documents));
        topology.nodes.push_back(Leaf(*shape.secondLeaf, tabsFor(*shape.secondLeaf), false));
    } else {
        topology.nodes.push_back(
            Leaf(shape.root, tabsFor(shape.root), request.region == EditorDockRegion::Documents));
    }

    for (const auto& [node, panes] : groups) {
        for (const auto& pane : panes) {
            topology.panes.push_back({.id = pane.state->dockPane,
                                      .semanticNode = node,
                                      .docked = true,
                                      .rawFloating = false});
        }
    }
    std::ranges::sort(topology.panes, {}, [](const auto& pane) { return pane.id.Value(); });
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

} // namespace duct::editor
