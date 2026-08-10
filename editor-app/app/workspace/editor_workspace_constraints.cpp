#include "editor-app/app/workspace/editor_workspace_constraints.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>
#include <unordered_map>
#include <utility>

namespace duct::editor {

namespace {

constexpr float kSceneWorkTrayMaximumLogicalHeight = 560.0F;
constexpr float kSceneWorkTrayMaximumHostShare = 0.45F;

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindNode(dgui::DguiDockTopologySnapshot& topology,
                            dgui::DguiDockSemanticNodeId id) noexcept
    -> dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindPane(const dgui::DguiDockTopologySnapshot& topology,
                            dgui::DguiDockPaneId id) noexcept -> const dgui::DguiDockPaneTopology* {
    const auto found = std::ranges::find(topology.panes, id, &dgui::DguiDockPaneTopology::id);
    return found == topology.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto LeafMinimumHeight(const dgui::DguiDockTopologySnapshot& topology,
                                     const dgui::DguiDockLeafNode& leaf) -> Result<float> {
    float minimum = 0.0F;
    for (const auto paneId : leaf.tabs) {
        const auto* pane = FindPane(topology, paneId);
        if (pane == nullptr) {
            return InvalidData<float>("Editor dock leaf references an unregistered pane");
        }
        minimum = std::max(minimum, pane->sizeConstraints.height.minimum);
    }
    return Result<float>::Ok(minimum);
}

[[nodiscard]] auto LeafPreferredHeight(
    const EditorPaneCatalog& catalog,
    const std::unordered_map<dgui::DguiDockPaneId, const EditorPaneInstanceState*>& paneStates,
    const dgui::DguiDockLeafNode& leaf, float uiScale) -> Result<float> {
    float preferred = 0.0F;
    for (const auto paneId : leaf.tabs) {
        const auto state = paneStates.find(paneId);
        if (state == paneStates.end()) {
            return InvalidData<float>("Editor dock leaf references an unregistered pane");
        }
        DUCT_TRY_ASSIGN(auto definition, catalog.Definition(state->second->kind));
        preferred = std::max(preferred, definition.get().preferredExtent.height * uiScale);
    }
    return Result<float>::Ok(preferred);
}

} // namespace

auto BuildEditorWorkspaceDockModel(const EditorWorkspaceDockModelRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot> {
    if (request.catalog == nullptr || request.topology == nullptr || request.panes.empty() ||
        !std::isfinite(request.uiScale) || request.uiScale <= 0.0F ||
        !std::isfinite(request.hostExtent.x) || !std::isfinite(request.hostExtent.y) ||
        request.hostExtent.x <= 0.0F || request.hostExtent.y <= 0.0F ||
        !std::isfinite(request.collapsedWorkTrayExtent) ||
        request.collapsedWorkTrayExtent <= 0.0F) {
        return InvalidData<dgui::DguiDockTopologySnapshot>(
            "Editor dock model requires a catalog, topology, panes, scale, and extents");
    }
    DUCT_TRY(dgui::ValidateDguiDockTopology(*request.topology));

    std::unordered_map<dgui::DguiDockPaneId, const EditorPaneInstanceState*> paneStates;
    paneStates.reserve(request.panes.size());
    for (const auto& pane : request.panes) {
        if (!paneStates.emplace(pane.dockPane, &pane).second) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Editor dock model contains duplicate pane IDs");
        }
    }

    dgui::DguiDockTopologySnapshot model = *request.topology;
    for (auto& node : model.nodes) {
        node.sizeConstraints = {};
    }
    for (auto& pane : model.panes) {
        const auto state = paneStates.find(pane.id);
        if (state == paneStates.end()) {
            return InvalidData<dgui::DguiDockTopologySnapshot>(
                "Editor dock topology contains a pane outside its runtime state");
        }
        DUCT_TRY_ASSIGN(auto definition, request.catalog->Definition(state->second->kind));
        pane.sizeConstraints = {
            .width =
                {
                    .minimum = definition.get().minimumExtent.width * request.uiScale,
                    .maximum = definition.get().maximumExtent.width.has_value()
                                   ? std::optional<float>{*definition.get().maximumExtent.width *
                                                          request.uiScale}
                                   : std::nullopt,
                },
            .height =
                {
                    .minimum = definition.get().minimumExtent.height * request.uiScale,
                    .maximum = definition.get().maximumExtent.height.has_value()
                                   ? std::optional<float>{*definition.get().maximumExtent.height *
                                                          request.uiScale}
                                   : std::nullopt,
                },
        };
    }

    for (const auto& paneState : request.panes) {
        if (paneState.kind != EditorPaneKind::Toolbox) {
            continue;
        }
        const auto pane =
            std::ranges::find(model.panes, paneState.dockPane, &dgui::DguiDockPaneTopology::id);
        if (pane == model.panes.end() || !pane->semanticNode.has_value()) {
            continue;
        }
        auto* node = FindNode(model, *pane->semanticNode);
        const auto* leaf =
            node != nullptr ? std::get_if<dgui::DguiDockLeafNode>(&node->content) : nullptr;
        if (leaf == nullptr || leaf->tabs.size() != 1 || leaf->tabs.front() != paneState.dockPane) {
            continue;
        }
        DUCT_TRY_ASSIGN(auto definition, request.catalog->Definition(EditorPaneKind::Toolbox));
        const float width =
            (paneState.toolboxContextDeckExpanded ? definition.get().preferredExtent.width
                                                  : definition.get().minimumExtent.width) *
            request.uiScale;
        node->sizeConstraints.width = dgui::DguiDockExtentLimits{
            .minimum = width,
            .maximum = width,
        };
    }

    if (request.workspaceKind == EditorWorkspaceKind::Scene) {
        auto* bottom = FindNode(model, scene_preset_nodes::Bottom);
        const auto* leaf =
            bottom != nullptr ? std::get_if<dgui::DguiDockLeafNode>(&bottom->content) : nullptr;
        if (leaf != nullptr) {
            DUCT_TRY_ASSIGN(const float minimum, LeafMinimumHeight(model, *leaf));
            if (request.workTrayOpen) {
                DUCT_TRY_ASSIGN(
                    const float preferred,
                    LeafPreferredHeight(*request.catalog, paneStates, *leaf, request.uiScale));
                const float responsiveMaximum =
                    std::min(kSceneWorkTrayMaximumLogicalHeight * request.uiScale,
                             request.hostExtent.y * kSceneWorkTrayMaximumHostShare);
                bottom->sizeConstraints.height = dgui::DguiDockExtentLimits{
                    .minimum = minimum,
                    .maximum = std::max({minimum, preferred, responsiveMaximum}),
                };
            } else {
                const float collapsed = request.collapsedWorkTrayExtent * request.uiScale;
                bottom->sizeConstraints.height = dgui::DguiDockExtentLimits{
                    .minimum = collapsed,
                    .maximum = collapsed,
                };
            }
        }
    }

    DUCT_TRY(dgui::ValidateDguiDockTopology(model));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(model));
}

} // namespace duct::editor
