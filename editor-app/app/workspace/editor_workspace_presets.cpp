#include "editor_workspace_presets.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr float kHierarchyShare = 0.32F;

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto Leaf(dgui::DguiDockSemanticNodeId id, std::vector<dgui::DguiDockPaneId> tabs,
                        bool persistent = false) -> dgui::DguiDockSemanticNode {
    const auto active =
        tabs.empty() ? std::nullopt : std::optional<dgui::DguiDockPaneId>{tabs.front()};
    return {
        .id = id,
        .content =
            dgui::DguiDockLeafNode{
                .tabs = std::move(tabs),
                .activeTab = active,
                .persistent = persistent,
            },
    };
}

[[nodiscard]] auto Split(dgui::DguiDockSemanticNodeId id, dgui::DguiDockSplitAxis axis,
                         dgui::DguiDockSemanticNodeId first, dgui::DguiDockSemanticNodeId second,
                         float ratio) -> dgui::DguiDockSemanticNode {
    return {
        .id = id,
        .content =
            dgui::DguiDockSplitNode{
                .axis = axis,
                .firstChild = first,
                .secondChild = second,
                .splitRatio = ratio,
            },
    };
}

[[nodiscard]] auto PaneTopology(const EditorPaneInstanceState& pane,
                                dgui::DguiDockSemanticNodeId node) -> dgui::DguiDockPaneTopology {
    return {.id = pane.dockPane, .semanticNode = node, .docked = true, .rawFloating = false};
}

[[nodiscard]] auto Definition(const EditorPaneCatalog& catalog, EditorPaneKind kind)
    -> Result<std::reference_wrapper<const EditorPaneDefinition>> {
    return catalog.Definition(kind);
}

[[nodiscard]] auto PreferredWidth(const EditorPaneCatalog& catalog, EditorPaneKind kind)
    -> Result<float> {
    auto definition = Definition(catalog, kind);
    if (definition.IsErr()) {
        return Result<float>::Err(std::move(definition).TakeError());
    }
    return Result<float>::Ok(definition.Unwrap().get().preferredExtent.width);
}

[[nodiscard]] auto PreferredHeight(const EditorPaneCatalog& catalog, EditorPaneKind kind)
    -> Result<float> {
    auto definition = Definition(catalog, kind);
    if (definition.IsErr()) {
        return Result<float>::Err(std::move(definition).TakeError());
    }
    return Result<float>::Ok(definition.Unwrap().get().preferredExtent.height);
}

[[nodiscard]] auto MinimumExtent(const EditorPaneCatalog& catalog, EditorPaneKind kind)
    -> Result<EditorPaneExtent> {
    auto definition = Definition(catalog, kind);
    if (definition.IsErr()) {
        return Result<EditorPaneExtent>::Err(std::move(definition).TakeError());
    }
    return Result<EditorPaneExtent>::Ok(definition.Unwrap().get().minimumExtent);
}

} // namespace

auto BuildEditorSceneWorkspacePreset(const EditorPaneCatalog& catalog,
                                     const EditorSceneWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    if (!request.dockHost.IsValid() || !std::isfinite(request.hostExtent.x) ||
        !std::isfinite(request.hostExtent.y) || request.hostExtent.x <= 0.0F ||
        request.hostExtent.y <= 0.0F || request.panes.empty()) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Scene workspace preset requires a valid host, extent, and pane set");
    }

    std::unordered_map<EditorPaneKind, std::vector<const EditorPaneInstanceState*>> byKind;
    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::optional<EditorWorkspaceInstanceId> workspace;
    for (const auto& pane : request.panes) {
        auto supported = catalog.SupportsWorkspace(pane.kind, EditorWorkspaceKind::Scene);
        if (supported.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(supported).TakeError());
        }
        if (!pane.id.IsValid() || !pane.workspace.IsValid() || !pane.dockPane.IsValid() ||
            pane.workspaceKind != EditorWorkspaceKind::Scene || !supported.Unwrap() ||
            !paneIds.insert(pane.id).second || !dockPaneIds.insert(pane.dockPane).second ||
            (workspace.has_value() && workspace != pane.workspace) ||
            pane.windowHost.has_value() != pane.dockHost.has_value() ||
            pane.open != pane.windowHost.has_value() ||
            (pane.windowHost.has_value() && !pane.windowHost->IsValid()) ||
            (pane.dockHost.has_value() && !pane.dockHost->IsValid())) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace preset pane identities and ownership are inconsistent");
        }
        workspace = pane.workspace;
        byKind[pane.kind].push_back(&pane);
    }

    constexpr std::array kRequiredKinds{
        EditorPaneKind::Toolbox,   EditorPaneKind::SceneViewport, EditorPaneKind::Hierarchy,
        EditorPaneKind::Inspector, EditorPaneKind::AssetBrowser,  EditorPaneKind::Console,
        EditorPaneKind::OutputLog,
    };
    for (const auto kind : kRequiredKinds) {
        auto definition = catalog.Definition(kind);
        if (definition.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(definition).TakeError());
        }
        const auto found = byKind.find(kind);
        if (found == byKind.end() || found->second.empty() ||
            (definition.Unwrap().get().multiplicity == EditorPaneMultiplicity::SinglePerWorkspace &&
             found->second.size() != 1)) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace preset requires every built-in pane instance");
        }
    }
    if (byKind.size() != kRequiredKinds.size()) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Scene workspace preset received a pane from another workspace catalog");
    }

    const auto hosted = [&](EditorPaneKind kind) {
        std::vector<const EditorPaneInstanceState*> result;
        const auto found = byKind.find(kind);
        if (found == byKind.end()) {
            return result;
        }
        std::ranges::copy_if(found->second, std::back_inserter(result), [&](const auto* pane) {
            return pane->open && pane->dockHost == request.dockHost;
        });
        return result;
    };

    const auto toolbox = hosted(EditorPaneKind::Toolbox);
    const auto viewports = hosted(EditorPaneKind::SceneViewport);
    const auto hierarchy = hosted(EditorPaneKind::Hierarchy);
    const auto inspector = hosted(EditorPaneKind::Inspector);
    const auto assets = hosted(EditorPaneKind::AssetBrowser);
    const auto console = hosted(EditorPaneKind::Console);
    const auto output = hosted(EditorPaneKind::OutputLog);

    dgui::DguiDockTopologySnapshot topology{.host = request.dockHost};
    topology.nodes.reserve(9);
    topology.panes.reserve(request.panes.size());

    std::vector<dgui::DguiDockPaneId> documentTabs;
    for (const auto* pane : viewports) {
        documentTabs.push_back(pane->dockPane);
        topology.panes.push_back(PaneTopology(*pane, scene_preset_nodes::Documents));
    }
    topology.nodes.push_back(Leaf(scene_preset_nodes::Documents, std::move(documentTabs), true));
    dgui::DguiDockSemanticNodeId contentRoot = scene_preset_nodes::Documents;

    std::optional<dgui::DguiDockSemanticNodeId> rightRoot;
    if (!hierarchy.empty()) {
        topology.nodes.push_back(
            Leaf(scene_preset_nodes::Hierarchy, {hierarchy.front()->dockPane}));
        topology.panes.push_back(PaneTopology(*hierarchy.front(), scene_preset_nodes::Hierarchy));
        rightRoot = scene_preset_nodes::Hierarchy;
    }
    if (!inspector.empty()) {
        topology.nodes.push_back(
            Leaf(scene_preset_nodes::Inspector, {inspector.front()->dockPane}));
        topology.panes.push_back(PaneTopology(*inspector.front(), scene_preset_nodes::Inspector));
        if (rightRoot.has_value()) {
            topology.nodes.push_back(Split(scene_preset_nodes::RightStack,
                                           dgui::DguiDockSplitAxis::Vertical, *rightRoot,
                                           scene_preset_nodes::Inspector, kHierarchyShare));
            rightRoot = scene_preset_nodes::RightStack;
        } else {
            rightRoot = scene_preset_nodes::Inspector;
        }
    }
    if (rightRoot.has_value()) {
        auto documentMinimum = MinimumExtent(catalog, EditorPaneKind::SceneViewport);
        if (documentMinimum.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(
                std::move(documentMinimum).TakeError());
        }
        float availableWidth = request.hostExtent.x;
        if (!toolbox.empty()) {
            auto toolboxDefinition = catalog.Definition(EditorPaneKind::Toolbox);
            if (toolboxDefinition.IsErr()) {
                return Result<dgui::DguiDockTopologySnapshot>::Err(
                    std::move(toolboxDefinition).TakeError());
            }
            availableWidth -= toolbox.front()->toolboxContextDeckExpanded
                                  ? toolboxDefinition.Unwrap().get().preferredExtent.width
                                  : toolboxDefinition.Unwrap().get().minimumExtent.width;
        }
        float rightWidth = 0.0F;
        for (const auto kind : {EditorPaneKind::Hierarchy, EditorPaneKind::Inspector}) {
            const auto& panes = kind == EditorPaneKind::Hierarchy ? hierarchy : inspector;
            if (panes.empty()) {
                continue;
            }
            auto preferredWidth = PreferredWidth(catalog, kind);
            if (preferredWidth.IsErr()) {
                return Result<dgui::DguiDockTopologySnapshot>::Err(
                    std::move(preferredWidth).TakeError());
            }
            rightWidth = std::max(rightWidth, preferredWidth.Unwrap());
        }
        if (availableWidth <= rightWidth + documentMinimum.Unwrap().width) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace is too narrow for its document and right-stack minimums");
        }
        topology.nodes.push_back(Split(scene_preset_nodes::CenterRight,
                                       dgui::DguiDockSplitAxis::Horizontal,
                                       scene_preset_nodes::Documents, *rightRoot,
                                       (availableWidth - rightWidth) / availableWidth));
        contentRoot = scene_preset_nodes::CenterRight;
    }

    dgui::DguiDockSemanticNodeId mainRoot = contentRoot;
    if (!toolbox.empty()) {
        auto definition = catalog.Definition(EditorPaneKind::Toolbox);
        auto documentMinimum = MinimumExtent(catalog, EditorPaneKind::SceneViewport);
        if (definition.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(definition).TakeError());
        }
        if (documentMinimum.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(
                std::move(documentMinimum).TakeError());
        }
        const float toolboxWidth = toolbox.front()->toolboxContextDeckExpanded
                                       ? definition.Unwrap().get().preferredExtent.width
                                       : definition.Unwrap().get().minimumExtent.width;
        if (request.hostExtent.x <= toolboxWidth + documentMinimum.Unwrap().width) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace is too narrow for Toolbox and Documents");
        }
        topology.nodes.push_back(Leaf(scene_preset_nodes::Toolbox, {toolbox.front()->dockPane}));
        topology.panes.push_back(PaneTopology(*toolbox.front(), scene_preset_nodes::Toolbox));
        topology.nodes.push_back(
            Split(scene_preset_nodes::Main, dgui::DguiDockSplitAxis::Horizontal,
                  scene_preset_nodes::Toolbox, contentRoot, toolboxWidth / request.hostExtent.x));
        mainRoot = scene_preset_nodes::Main;
    }

    std::vector<const EditorPaneInstanceState*> bottomPanes;
    bottomPanes.insert(bottomPanes.end(), assets.begin(), assets.end());
    bottomPanes.insert(bottomPanes.end(), console.begin(), console.end());
    bottomPanes.insert(bottomPanes.end(), output.begin(), output.end());
    if (!bottomPanes.empty()) {
        std::vector<dgui::DguiDockPaneId> tabs;
        tabs.reserve(bottomPanes.size());
        for (const auto* pane : bottomPanes) {
            tabs.push_back(pane->dockPane);
            topology.panes.push_back(PaneTopology(*pane, scene_preset_nodes::Bottom));
        }
        float preferredBottomHeight = 0.0F;
        for (const auto* pane : bottomPanes) {
            auto preferredHeight = PreferredHeight(catalog, pane->kind);
            if (preferredHeight.IsErr()) {
                return Result<dgui::DguiDockTopologySnapshot>::Err(
                    std::move(preferredHeight).TakeError());
            }
            preferredBottomHeight = std::max(preferredBottomHeight, preferredHeight.Unwrap());
        }
        auto documentMinimum = MinimumExtent(catalog, EditorPaneKind::SceneViewport);
        if (documentMinimum.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(
                std::move(documentMinimum).TakeError());
        }
        if (request.hostExtent.y <= preferredBottomHeight + documentMinimum.Unwrap().height) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace is too short for Main and Bottom preset regions");
        }
        topology.nodes.push_back(Leaf(scene_preset_nodes::Bottom, std::move(tabs)));
        topology.nodes.push_back(
            Split(scene_preset_nodes::Root, dgui::DguiDockSplitAxis::Vertical, mainRoot,
                  scene_preset_nodes::Bottom,
                  (request.hostExtent.y - preferredBottomHeight) / request.hostExtent.y));
        topology.root = scene_preset_nodes::Root;
    } else {
        topology.root = mainRoot;
    }

    auto valid = dgui::ValidateDguiDockTopology(topology);
    if (valid.IsErr()) {
        return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(valid).TakeError());
    }
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

} // namespace duct::editor
