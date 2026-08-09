#include "editor_workspace_presets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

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

constexpr float kHierarchyShare = 0.42F;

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

[[nodiscard]] auto PopulatePaneConstraints(const EditorPaneCatalog& catalog,
                                           std::span<const EditorPaneInstanceState> panes,
                                           dgui::DguiDockTopologySnapshot& topology)
    -> Result<void> {
    for (auto& dockPane : topology.panes) {
        const auto state =
            std::ranges::find(panes, dockPane.id, &EditorPaneInstanceState::dockPane);
        if (state == panes.end()) {
            return InvalidData<void>(
                "Workspace topology contains a pane outside its preset request");
        }
        DUCT_TRY_ASSIGN(auto definition, catalog.Definition(state->kind));
        dockPane.sizeConstraints = {
            .width = {.minimum = definition.get().minimumExtent.width},
            .height = {.minimum = definition.get().minimumExtent.height},
        };
    }
    return Result<void>::Ok();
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

    float workAreaWidth = request.hostExtent.x;
    if (rightRoot.has_value()) {
        auto documentMinimum = MinimumExtent(catalog, EditorPaneKind::SceneViewport);
        if (documentMinimum.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(
                std::move(documentMinimum).TakeError());
        }
        float toolboxWidth = 0.0F;
        if (!toolbox.empty()) {
            auto toolboxDefinition = catalog.Definition(EditorPaneKind::Toolbox);
            if (toolboxDefinition.IsErr()) {
                return Result<dgui::DguiDockTopologySnapshot>::Err(
                    std::move(toolboxDefinition).TakeError());
            }
            toolboxWidth = toolbox.front()->toolboxContextDeckExpanded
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
        if (request.hostExtent.x <= rightWidth + toolboxWidth + documentMinimum.Unwrap().width) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace is too narrow for its document and right-stack minimums");
        }
        workAreaWidth = request.hostExtent.x - rightWidth;
    }

    dgui::DguiDockSemanticNodeId mainRoot = scene_preset_nodes::Documents;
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
        if (workAreaWidth <= toolboxWidth + documentMinimum.Unwrap().width) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Scene workspace is too narrow for Toolbox and Documents");
        }
        topology.nodes.push_back(Leaf(scene_preset_nodes::Toolbox, {toolbox.front()->dockPane}));
        topology.panes.push_back(PaneTopology(*toolbox.front(), scene_preset_nodes::Toolbox));
        topology.nodes.push_back(Split(scene_preset_nodes::Main,
                                       dgui::DguiDockSplitAxis::Horizontal,
                                       scene_preset_nodes::Toolbox, scene_preset_nodes::Documents,
                                       toolboxWidth / workAreaWidth));
        mainRoot = scene_preset_nodes::Main;
    }

    dgui::DguiDockSemanticNodeId workAreaRoot = mainRoot;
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
            Split(scene_preset_nodes::WorkArea, dgui::DguiDockSplitAxis::Vertical, mainRoot,
                  scene_preset_nodes::Bottom,
                  (request.hostExtent.y - preferredBottomHeight) / request.hostExtent.y));
        workAreaRoot = scene_preset_nodes::WorkArea;
    }

    if (rightRoot.has_value()) {
        topology.nodes.push_back(Split(scene_preset_nodes::Root,
                                       dgui::DguiDockSplitAxis::Horizontal, workAreaRoot,
                                       *rightRoot, workAreaWidth / request.hostExtent.x));
        topology.root = scene_preset_nodes::Root;
    } else {
        topology.root = workAreaRoot;
    }

    DUCT_TRY(PopulatePaneConstraints(catalog, request.panes, topology));
    auto valid = dgui::ValidateDguiDockTopology(topology);
    if (valid.IsErr()) {
        return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(valid).TakeError());
    }
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

auto ResizeEditorDockGroup(EditorDockGroupResizeRequest request)
    -> Result<EditorDockGroupResizeResult> {
    if (!request.groupNode.IsValid() || !std::isfinite(request.expandedExtent) ||
        !std::isfinite(request.collapsedExtent) || !std::isfinite(request.siblingMinimumExtent) ||
        !std::isfinite(request.uiScale) || request.collapsedExtent <= 0.0F ||
        request.expandedExtent <= request.collapsedExtent || request.siblingMinimumExtent <= 0.0F ||
        request.uiScale <= 0.0F) {
        return InvalidData<EditorDockGroupResizeResult>(
            "Dock group resize requires valid identity and logical extents");
    }
    auto valid = dgui::ValidateDguiDockTopology(request.topology);
    if (valid.IsErr()) {
        return Result<EditorDockGroupResizeResult>::Err(std::move(valid).TakeError());
    }

    auto group = std::ranges::find(request.topology.nodes, request.groupNode,
                                   &dgui::DguiDockSemanticNode::id);
    if (group == request.topology.nodes.end() ||
        std::get_if<dgui::DguiDockLeafNode>(&group->content) == nullptr) {
        return InvalidData<EditorDockGroupResizeResult>(
            "Dock group resize requires an existing semantic leaf");
    }
    auto parent = std::ranges::find_if(request.topology.nodes, [&](const auto& node) {
        const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node.content);
        return split != nullptr &&
               (split->firstChild == request.groupNode || split->secondChild == request.groupNode);
    });
    auto* split = parent != request.topology.nodes.end()
                      ? std::get_if<dgui::DguiDockSplitNode>(&parent->content)
                      : nullptr;
    if (split == nullptr || split->axis != dgui::DguiDockSplitAxis::Vertical) {
        return InvalidData<EditorDockGroupResizeResult>(
            "Dock group resize requires a direct vertical split parent");
    }

    const float parentExtent = parent->rect.Height();
    const float currentExtent = group->rect.Height();
    if (!std::isfinite(parentExtent) || parentExtent <= 0.0F || !std::isfinite(currentExtent) ||
        currentExtent < 0.0F) {
        return InvalidData<EditorDockGroupResizeResult>(
            "Dock group resize requires observed dock geometry");
    }
    const float collapsedOutput = request.collapsedExtent * request.uiScale;
    const float maximumOutput = parentExtent - request.siblingMinimumExtent * request.uiScale;
    if (maximumOutput <= collapsedOutput) {
        return InvalidData<EditorDockGroupResizeResult>(
            "Dock group resize cannot preserve the sibling minimum extent");
    }

    float rememberedExpandedExtent = request.expandedExtent;
    if (!request.expanded && currentExtent > collapsedOutput) {
        rememberedExpandedExtent = currentExtent / request.uiScale;
    }
    const float requestedOutput =
        (request.expanded ? rememberedExpandedExtent : request.collapsedExtent) * request.uiScale;
    const float targetOutput = std::clamp(requestedOutput, collapsedOutput, maximumOutput);
    const bool groupIsFirst = split->firstChild == request.groupNode;
    split->splitRatio =
        groupIsFirst ? targetOutput / parentExtent : 1.0F - targetOutput / parentExtent;

    DUCT_TRY(dgui::ValidateDguiDockTopology(request.topology));
    return Result<EditorDockGroupResizeResult>::Ok({
        .topology = std::move(request.topology),
        .rememberedExpandedExtent = rememberedExpandedExtent,
    });
}

namespace {

using PaneGroups = std::unordered_map<EditorPaneKind, std::vector<const EditorPaneInstanceState*>>;

[[nodiscard]] auto ValidatePaneGroups(const EditorPaneCatalog& catalog,
                                      const EditorWorkspacePresetRequest& request,
                                      std::span<const EditorPaneKind> requiredKinds)
    -> Result<PaneGroups> {
    if (request.workspaceKind == EditorWorkspaceKind::Scene || !request.dockHost.IsValid() ||
        !std::isfinite(request.hostExtent.x) || !std::isfinite(request.hostExtent.y) ||
        request.hostExtent.x <= 0.0F || request.hostExtent.y <= 0.0F || request.panes.empty()) {
        return InvalidData<PaneGroups>(
            "Non-Scene workspace preset requires a valid kind, host, extent, and pane set");
    }

    PaneGroups groups;
    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::optional<EditorWorkspaceInstanceId> workspace;
    for (const auto& pane : request.panes) {
        auto supported = catalog.SupportsWorkspace(pane.kind, request.workspaceKind);
        if (supported.IsErr()) {
            return Result<PaneGroups>::Err(std::move(supported).TakeError());
        }
        if (!pane.id.IsValid() || !pane.workspace.IsValid() || !pane.dockPane.IsValid() ||
            pane.workspaceKind != request.workspaceKind || !supported.Unwrap() ||
            !paneIds.insert(pane.id).second || !dockPaneIds.insert(pane.dockPane).second ||
            (workspace.has_value() && workspace != pane.workspace) ||
            pane.windowHost.has_value() != pane.dockHost.has_value() ||
            pane.open != pane.windowHost.has_value() ||
            (pane.windowHost.has_value() && !pane.windowHost->IsValid()) ||
            (pane.dockHost.has_value() && !pane.dockHost->IsValid())) {
            return InvalidData<PaneGroups>(
                "Workspace preset pane identities and ownership are inconsistent");
        }
        workspace = pane.workspace;
        groups[pane.kind].push_back(&pane);
    }

    for (const auto kind : requiredKinds) {
        auto definition = catalog.Definition(kind);
        if (definition.IsErr()) {
            return Result<PaneGroups>::Err(std::move(definition).TakeError());
        }
        const auto found = groups.find(kind);
        if (found == groups.end() || found->second.empty() ||
            (definition.Unwrap().get().multiplicity == EditorPaneMultiplicity::SinglePerWorkspace &&
             found->second.size() != 1)) {
            return InvalidData<PaneGroups>(
                "Workspace preset requires every built-in pane instance exactly once");
        }
    }
    if (groups.size() != requiredKinds.size()) {
        return InvalidData<PaneGroups>(
            "Workspace preset received a pane outside its built-in pane set");
    }
    return Result<PaneGroups>::Ok(std::move(groups));
}

[[nodiscard]] auto Hosted(const PaneGroups& groups, EditorPaneKind kind, dgui::DguiDockHostId host)
    -> std::vector<const EditorPaneInstanceState*> {
    std::vector<const EditorPaneInstanceState*> panes;
    const auto found = groups.find(kind);
    if (found == groups.end()) {
        return panes;
    }
    std::ranges::copy_if(found->second, std::back_inserter(panes),
                         [&](const auto* pane) { return pane->open && pane->dockHost == host; });
    return panes;
}

void AppendLeaf(dgui::DguiDockTopologySnapshot& topology, dgui::DguiDockSemanticNodeId node,
                std::span<const EditorPaneInstanceState* const> panes, bool persistent = false) {
    std::vector<dgui::DguiDockPaneId> tabs;
    tabs.reserve(panes.size());
    for (const auto* pane : panes) {
        tabs.push_back(pane->dockPane);
        topology.panes.push_back(PaneTopology(*pane, node));
    }
    topology.nodes.push_back(Leaf(node, std::move(tabs), persistent));
}

[[nodiscard]] auto ToolboxWidth(const EditorPaneCatalog& catalog,
                                const EditorPaneInstanceState& toolbox) -> Result<float> {
    auto definition = catalog.Definition(EditorPaneKind::Toolbox);
    if (definition.IsErr()) {
        return Result<float>::Err(std::move(definition).TakeError());
    }
    return Result<float>::Ok(toolbox.toolboxContextDeckExpanded
                                 ? definition.Unwrap().get().preferredExtent.width
                                 : definition.Unwrap().get().minimumExtent.width);
}

[[nodiscard]] auto ResolveSecondaryWidth(const EditorPaneCatalog& catalog,
                                         EditorPaneKind preferredSecondaryKind,
                                         EditorPaneKind minimumSecondaryKind,
                                         EditorPaneKind minimumPrimaryKind, float availableWidth)
    -> Result<float> {
    DUCT_TRY_ASSIGN(auto preferred, PreferredWidth(catalog, preferredSecondaryKind));
    DUCT_TRY_ASSIGN(auto secondaryMinimum, MinimumExtent(catalog, minimumSecondaryKind));
    DUCT_TRY_ASSIGN(auto primaryMinimum, MinimumExtent(catalog, minimumPrimaryKind));
    const float maximumSecondary = availableWidth - primaryMinimum.width;
    constexpr float kNativePaneRoundingTolerance = 1.0F;
    if (maximumSecondary + kNativePaneRoundingTolerance < secondaryMinimum.width) {
        return InvalidData<float>(
            "Workspace width cannot satisfy both primary and secondary pane minimums");
    }
    return Result<float>::Ok(std::min(preferred, maximumSecondary));
}

[[nodiscard]] auto BuildMaterialsPreset(const EditorPaneCatalog& catalog,
                                        const EditorWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    constexpr std::array kKinds{
        EditorPaneKind::Toolbox,
        EditorPaneKind::MaterialGraph,
        EditorPaneKind::MaterialPreview,
        EditorPaneKind::MaterialParameters,
        EditorPaneKind::MaterialNodeInspector,
        EditorPaneKind::MaterialAssetPicker,
    };
    auto groupsResult = ValidatePaneGroups(catalog, request, kKinds);
    if (groupsResult.IsErr()) {
        return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(groupsResult).TakeError());
    }
    const auto& groups = groupsResult.Unwrap();
    const auto toolbox = Hosted(groups, EditorPaneKind::Toolbox, request.dockHost);
    const auto graph = Hosted(groups, EditorPaneKind::MaterialGraph, request.dockHost);
    const auto preview = Hosted(groups, EditorPaneKind::MaterialPreview, request.dockHost);
    const auto parameters = Hosted(groups, EditorPaneKind::MaterialParameters, request.dockHost);
    const auto inspector = Hosted(groups, EditorPaneKind::MaterialNodeInspector, request.dockHost);
    const auto assets = Hosted(groups, EditorPaneKind::MaterialAssetPicker, request.dockHost);

    dgui::DguiDockTopologySnapshot topology{.host = request.dockHost};
    std::vector<const EditorPaneInstanceState*> documents;
    documents.insert(documents.end(), graph.begin(), graph.end());
    documents.insert(documents.end(), preview.begin(), preview.end());
    AppendLeaf(topology, materials_preset_nodes::Documents, documents, true);
    dgui::DguiDockSemanticNodeId contentRoot = materials_preset_nodes::Documents;

    std::optional<dgui::DguiDockSemanticNodeId> rightRoot;
    if (!parameters.empty()) {
        AppendLeaf(topology, materials_preset_nodes::Parameters, parameters);
        rightRoot = materials_preset_nodes::Parameters;
    }
    if (!inspector.empty()) {
        AppendLeaf(topology, materials_preset_nodes::Inspector, inspector);
        if (rightRoot.has_value()) {
            topology.nodes.push_back(Split(materials_preset_nodes::RightStack,
                                           dgui::DguiDockSplitAxis::Vertical, *rightRoot,
                                           materials_preset_nodes::Inspector, kHierarchyShare));
            rightRoot = materials_preset_nodes::RightStack;
        } else {
            rightRoot = materials_preset_nodes::Inspector;
        }
    }

    float availableWidth = request.hostExtent.x;
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        availableWidth -= width.Unwrap();
    }
    if (rightRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto rightWidth,
                        ResolveSecondaryWidth(catalog, EditorPaneKind::MaterialParameters,
                                              EditorPaneKind::MaterialParameters,
                                              EditorPaneKind::MaterialGraph, availableWidth));
        topology.nodes.push_back(Split(materials_preset_nodes::CenterRight,
                                       dgui::DguiDockSplitAxis::Horizontal,
                                       materials_preset_nodes::Documents, *rightRoot,
                                       (availableWidth - rightWidth) / availableWidth));
        contentRoot = materials_preset_nodes::CenterRight;
    }

    dgui::DguiDockSemanticNodeId mainRoot = contentRoot;
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        AppendLeaf(topology, materials_preset_nodes::Toolbox, toolbox);
        topology.nodes.push_back(Split(
            materials_preset_nodes::Main, dgui::DguiDockSplitAxis::Horizontal,
            materials_preset_nodes::Toolbox, contentRoot, width.Unwrap() / request.hostExtent.x));
        mainRoot = materials_preset_nodes::Main;
    }

    if (!assets.empty()) {
        auto height = PreferredHeight(catalog, EditorPaneKind::MaterialAssetPicker);
        auto minimum = MinimumExtent(catalog, EditorPaneKind::MaterialGraph);
        if (height.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(height).TakeError());
        }
        if (minimum.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(minimum).TakeError());
        }
        if (request.hostExtent.y <= height.Unwrap() + minimum.Unwrap().height) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Materials workspace is too short for documents and asset picker");
        }
        AppendLeaf(topology, materials_preset_nodes::Bottom, assets);
        topology.nodes.push_back(
            Split(materials_preset_nodes::Root, dgui::DguiDockSplitAxis::Vertical, mainRoot,
                  materials_preset_nodes::Bottom,
                  (request.hostExtent.y - height.Unwrap()) / request.hostExtent.y));
        topology.root = materials_preset_nodes::Root;
    } else {
        topology.root = mainRoot;
    }
    DUCT_TRY(PopulatePaneConstraints(catalog, request.panes, topology));
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

[[nodiscard]] auto BuildAnimationPreset(const EditorPaneCatalog& catalog,
                                        const EditorWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    constexpr std::array kKinds{
        EditorPaneKind::Toolbox,  EditorPaneKind::RigPreview,  EditorPaneKind::TrackList,
        EditorPaneKind::Timeline, EditorPaneKind::CurveEditor, EditorPaneKind::KeyInspector,
    };
    auto groupsResult = ValidatePaneGroups(catalog, request, kKinds);
    if (groupsResult.IsErr()) {
        return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(groupsResult).TakeError());
    }
    const auto& groups = groupsResult.Unwrap();
    const auto toolbox = Hosted(groups, EditorPaneKind::Toolbox, request.dockHost);
    const auto rig = Hosted(groups, EditorPaneKind::RigPreview, request.dockHost);
    const auto tracks = Hosted(groups, EditorPaneKind::TrackList, request.dockHost);
    const auto timeline = Hosted(groups, EditorPaneKind::Timeline, request.dockHost);
    const auto curves = Hosted(groups, EditorPaneKind::CurveEditor, request.dockHost);
    const auto inspector = Hosted(groups, EditorPaneKind::KeyInspector, request.dockHost);

    dgui::DguiDockTopologySnapshot topology{.host = request.dockHost};
    std::optional<dgui::DguiDockSemanticNodeId> centralRoot;
    if (!rig.empty()) {
        AppendLeaf(topology, animation_preset_nodes::RigPreview, rig, true);
        centralRoot = animation_preset_nodes::RigPreview;
    }
    std::vector<const EditorPaneInstanceState*> timelineDocuments;
    timelineDocuments.insert(timelineDocuments.end(), timeline.begin(), timeline.end());
    timelineDocuments.insert(timelineDocuments.end(), curves.begin(), curves.end());
    if (!timelineDocuments.empty()) {
        AppendLeaf(topology, animation_preset_nodes::TimelineDocuments, timelineDocuments,
                   !centralRoot.has_value());
        if (centralRoot.has_value()) {
            auto timelineHeight = PreferredHeight(catalog, EditorPaneKind::Timeline);
            if (timelineHeight.IsErr()) {
                return Result<dgui::DguiDockTopologySnapshot>::Err(
                    std::move(timelineHeight).TakeError());
            }
            if (request.hostExtent.y <= timelineHeight.Unwrap()) {
                return InvalidData<dgui::DguiDockTopologySnapshot>(
                    "Animation workspace is too short for rig and timeline panes");
            }
            topology.nodes.push_back(
                Split(animation_preset_nodes::CentralStack, dgui::DguiDockSplitAxis::Vertical,
                      *centralRoot, animation_preset_nodes::TimelineDocuments,
                      (request.hostExtent.y - timelineHeight.Unwrap()) / request.hostExtent.y));
            centralRoot = animation_preset_nodes::CentralStack;
        } else {
            centralRoot = animation_preset_nodes::TimelineDocuments;
        }
    }
    if (!centralRoot.has_value()) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Animation workspace requires at least one hosted document pane");
    }

    std::optional<dgui::DguiDockSemanticNodeId> rightRoot;
    if (!tracks.empty()) {
        AppendLeaf(topology, animation_preset_nodes::Tracks, tracks);
        rightRoot = animation_preset_nodes::Tracks;
    }
    if (!inspector.empty()) {
        AppendLeaf(topology, animation_preset_nodes::Inspector, inspector);
        if (rightRoot.has_value()) {
            topology.nodes.push_back(Split(animation_preset_nodes::RightStack,
                                           dgui::DguiDockSplitAxis::Vertical, *rightRoot,
                                           animation_preset_nodes::Inspector, kHierarchyShare));
            rightRoot = animation_preset_nodes::RightStack;
        } else {
            rightRoot = animation_preset_nodes::Inspector;
        }
    }

    float availableWidth = request.hostExtent.x;
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        availableWidth -= width.Unwrap();
    }
    dgui::DguiDockSemanticNodeId contentRoot = *centralRoot;
    if (rightRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto rightWidth,
                        ResolveSecondaryWidth(catalog, EditorPaneKind::TrackList,
                                              EditorPaneKind::KeyInspector,
                                              EditorPaneKind::RigPreview, availableWidth));
        topology.nodes.push_back(Split(animation_preset_nodes::CenterRight,
                                       dgui::DguiDockSplitAxis::Horizontal, *centralRoot,
                                       *rightRoot, (availableWidth - rightWidth) / availableWidth));
        contentRoot = animation_preset_nodes::CenterRight;
    }
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        AppendLeaf(topology, animation_preset_nodes::Toolbox, toolbox);
        topology.nodes.push_back(Split(
            animation_preset_nodes::Root, dgui::DguiDockSplitAxis::Horizontal,
            animation_preset_nodes::Toolbox, contentRoot, width.Unwrap() / request.hostExtent.x));
        topology.root = animation_preset_nodes::Root;
    } else {
        topology.root = contentRoot;
    }
    DUCT_TRY(PopulatePaneConstraints(catalog, request.panes, topology));
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

[[nodiscard]] auto BuildProfilerPreset(const EditorPaneCatalog& catalog,
                                       const EditorWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    constexpr std::array kKinds{
        EditorPaneKind::Toolbox,  EditorPaneKind::FrameGraph,     EditorPaneKind::ThreadTimeline,
        EditorPaneKind::Hotspots, EditorPaneKind::FrameInspector,
    };
    auto groupsResult = ValidatePaneGroups(catalog, request, kKinds);
    if (groupsResult.IsErr()) {
        return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(groupsResult).TakeError());
    }
    const auto& groups = groupsResult.Unwrap();
    const auto toolbox = Hosted(groups, EditorPaneKind::Toolbox, request.dockHost);
    const auto frame = Hosted(groups, EditorPaneKind::FrameGraph, request.dockHost);
    const auto threads = Hosted(groups, EditorPaneKind::ThreadTimeline, request.dockHost);
    const auto hotspots = Hosted(groups, EditorPaneKind::Hotspots, request.dockHost);
    const auto inspector = Hosted(groups, EditorPaneKind::FrameInspector, request.dockHost);

    dgui::DguiDockTopologySnapshot topology{.host = request.dockHost};
    std::optional<dgui::DguiDockSemanticNodeId> centralRoot;
    if (!frame.empty()) {
        AppendLeaf(topology, profiler_preset_nodes::FrameGraph, frame, true);
        centralRoot = profiler_preset_nodes::FrameGraph;
    }
    if (!threads.empty()) {
        AppendLeaf(topology, profiler_preset_nodes::ThreadTimeline, threads,
                   !centralRoot.has_value());
        if (centralRoot.has_value()) {
            topology.nodes.push_back(Split(profiler_preset_nodes::CentralStack,
                                           dgui::DguiDockSplitAxis::Vertical, *centralRoot,
                                           profiler_preset_nodes::ThreadTimeline, 0.58F));
            centralRoot = profiler_preset_nodes::CentralStack;
        } else {
            centralRoot = profiler_preset_nodes::ThreadTimeline;
        }
    }
    if (!centralRoot.has_value()) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Profiler workspace requires at least one hosted central pane");
    }

    std::optional<dgui::DguiDockSemanticNodeId> rightRoot;
    if (!hotspots.empty()) {
        AppendLeaf(topology, profiler_preset_nodes::Hotspots, hotspots);
        rightRoot = profiler_preset_nodes::Hotspots;
    }
    if (!inspector.empty()) {
        AppendLeaf(topology, profiler_preset_nodes::Inspector, inspector);
        if (rightRoot.has_value()) {
            topology.nodes.push_back(Split(profiler_preset_nodes::RightStack,
                                           dgui::DguiDockSplitAxis::Vertical, *rightRoot,
                                           profiler_preset_nodes::Inspector, kHierarchyShare));
            rightRoot = profiler_preset_nodes::RightStack;
        } else {
            rightRoot = profiler_preset_nodes::Inspector;
        }
    }

    float availableWidth = request.hostExtent.x;
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        availableWidth -= width.Unwrap();
    }
    dgui::DguiDockSemanticNodeId contentRoot = *centralRoot;
    if (rightRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto rightWidth,
                        ResolveSecondaryWidth(catalog, EditorPaneKind::Hotspots,
                                              EditorPaneKind::Hotspots, EditorPaneKind::FrameGraph,
                                              availableWidth));
        topology.nodes.push_back(Split(profiler_preset_nodes::CenterRight,
                                       dgui::DguiDockSplitAxis::Horizontal, *centralRoot,
                                       *rightRoot, (availableWidth - rightWidth) / availableWidth));
        contentRoot = profiler_preset_nodes::CenterRight;
    }
    if (!toolbox.empty()) {
        auto width = ToolboxWidth(catalog, *toolbox.front());
        if (width.IsErr()) {
            return Result<dgui::DguiDockTopologySnapshot>::Err(std::move(width).TakeError());
        }
        AppendLeaf(topology, profiler_preset_nodes::Toolbox, toolbox);
        topology.nodes.push_back(Split(
            profiler_preset_nodes::Root, dgui::DguiDockSplitAxis::Horizontal,
            profiler_preset_nodes::Toolbox, contentRoot, width.Unwrap() / request.hostExtent.x));
        topology.root = profiler_preset_nodes::Root;
    } else {
        topology.root = contentRoot;
    }
    DUCT_TRY(PopulatePaneConstraints(catalog, request.panes, topology));
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

} // namespace

auto BuildEditorWorkspacePreset(const EditorPaneCatalog& catalog,
                                const EditorWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    switch (request.workspaceKind) {
    case EditorWorkspaceKind::Scene:
        return BuildEditorSceneWorkspacePreset(catalog, {.dockHost = request.dockHost,
                                                         .hostExtent = request.hostExtent,
                                                         .panes = request.panes});
    case EditorWorkspaceKind::Materials:
        return BuildMaterialsPreset(catalog, request);
    case EditorWorkspaceKind::Animation:
        return BuildAnimationPreset(catalog, request);
    case EditorWorkspaceKind::Profiler:
        return BuildProfilerPreset(catalog, request);
    }
    return InvalidData<dgui::DguiDockTopologySnapshot>("Workspace preset kind is invalid");
}

} // namespace duct::editor
