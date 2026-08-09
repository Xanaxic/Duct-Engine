#include "editor-app/app/workspace/editor_workspace_constraints.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

struct AxisLimits {
    float minimum = 0.0F;
    std::optional<float> maximum;
};

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto ExtentForAxis(const EditorPaneExtent& extent,
                                           dgui::DguiDockSplitAxis axis) noexcept -> float {
    return axis == dgui::DguiDockSplitAxis::Horizontal ? extent.width : extent.height;
}

[[nodiscard]] auto CombineSubtreeLimits(const AxisLimits& first, const AxisLimits& second,
                                        bool childrenSplitOnQueriedAxis, float separator)
    -> AxisLimits {
    if (childrenSplitOnQueriedAxis) {
        AxisLimits combined{.minimum = first.minimum + separator + second.minimum};
        if (first.maximum.has_value() && second.maximum.has_value()) {
            combined.maximum = *first.maximum + separator + *second.maximum;
        }
        return combined;
    }

    AxisLimits combined{.minimum = std::max(first.minimum, second.minimum)};
    if (first.maximum.has_value() && second.maximum.has_value()) {
        combined.maximum = std::min(*first.maximum, *second.maximum);
    } else if (first.maximum.has_value()) {
        combined.maximum = first.maximum;
    } else if (second.maximum.has_value()) {
        combined.maximum = second.maximum;
    }
    return combined;
}

class SceneConstraintResolver final {
  public:
    explicit SceneConstraintResolver(const EditorSceneWorkspaceConstraintRequest& request)
        : request_(request) {
        for (const auto& pane : request.panes) {
            panes_.emplace(pane.dockPane, &pane);
        }
    }

    [[nodiscard]] auto Build() -> Result<EditorSceneWorkspaceConstraints> {
        EditorSceneWorkspaceConstraints constraints;
        constraints.splitConstraints.reserve(request_.topology->nodes.size());
        constraints.paneConstraints.reserve(request_.panes.size());
        if (panes_.size() != request_.panes.size()) {
            return InvalidData<EditorSceneWorkspaceConstraints>(
                "Scene workspace constraint input contains duplicate pane ids");
        }
        for (const auto& pane : request_.panes) {
            DUCT_TRY_ASSIGN(auto definition, request_.catalog->Definition(pane.kind));
            constraints.paneConstraints.emplace(
                pane.dockPane,
                dgui::DguiDockPaneSizeConstraints{
                    .width = {.minimum = definition.get().minimumExtent.width * request_.uiScale},
                    .height = {.minimum = definition.get().minimumExtent.height * request_.uiScale},
                });
        }

        std::unordered_set<dgui::DguiDockPaneId> projectedDockedPanes;
        projectedDockedPanes.reserve(request_.panes.size());
        for (const auto& node : request_.topology->nodes) {
            const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node.content);
            if (split == nullptr) {
                const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&node.content);
                if (leaf == nullptr) {
                    return InvalidData<EditorSceneWorkspaceConstraints>(
                        "Scene workspace semantic node has invalid content");
                }
                DUCT_TRY_ASSIGN(auto width,
                                ResolveLeaf(node, *leaf, dgui::DguiDockSplitAxis::Horizontal));
                DUCT_TRY_ASSIGN(auto height,
                                ResolveLeaf(node, *leaf, dgui::DguiDockSplitAxis::Vertical));
                const dgui::DguiDockPaneSizeConstraints paneConstraints{
                    .width = {.minimum = width.minimum, .maximum = width.maximum},
                    .height = {.minimum = height.minimum, .maximum = height.maximum},
                };
                for (const auto pane : leaf->tabs) {
                    if (!projectedDockedPanes.emplace(pane).second) {
                        return InvalidData<EditorSceneWorkspaceConstraints>(
                            "Scene workspace pane is present in more than one semantic leaf");
                    }
                    constraints.paneConstraints.insert_or_assign(pane, paneConstraints);
                }
                continue;
            }
            DUCT_TRY_ASSIGN(auto first, Resolve(split->firstChild, split->axis));
            DUCT_TRY_ASSIGN(auto second, Resolve(split->secondChild, split->axis));
            if ((first.maximum.has_value() && *first.maximum < first.minimum) ||
                (second.maximum.has_value() && *second.maximum < second.minimum)) {
                return InvalidData<EditorSceneWorkspaceConstraints>(
                    "Scene workspace pane policy produced a maximum below its minimum");
            }
            constraints.splitConstraints.push_back({
                .node = node.id,
                .first = {.minimum = first.minimum, .maximum = first.maximum},
                .second = {.minimum = second.minimum, .maximum = second.maximum},
            });
        }
        return Result<EditorSceneWorkspaceConstraints>::Ok(std::move(constraints));
    }

  private:
    [[nodiscard]] auto FindNode(dgui::DguiDockSemanticNodeId id) const
        -> const dgui::DguiDockSemanticNode* {
        const auto found =
            std::ranges::find(request_.topology->nodes, id, &dgui::DguiDockSemanticNode::id);
        return found == request_.topology->nodes.end() ? nullptr : &*found;
    }

    [[nodiscard]] auto ResolveLeaf(const dgui::DguiDockSemanticNode& node,
                                   const dgui::DguiDockLeafNode& leaf,
                                   dgui::DguiDockSplitAxis axis) const -> Result<AxisLimits> {
        AxisLimits limits{};
        bool toolboxOnly = leaf.tabs.size() == 1;
        const EditorPaneInstanceState* toolbox = nullptr;
        for (const auto tab : leaf.tabs) {
            const auto pane = panes_.find(tab);
            if (pane == panes_.end()) {
                return InvalidData<AxisLimits>(
                    "Scene workspace dock leaf references a pane outside its runtime state");
            }
            DUCT_TRY_ASSIGN(auto definition, request_.catalog->Definition(pane->second->kind));
            limits.minimum =
                std::max(limits.minimum,
                         ExtentForAxis(definition.get().minimumExtent, axis) * request_.uiScale);
            if (pane->second->kind == EditorPaneKind::Toolbox) {
                toolbox = pane->second;
            } else {
                toolboxOnly = false;
            }
        }

        if (axis == dgui::DguiDockSplitAxis::Horizontal && toolboxOnly && toolbox != nullptr) {
            DUCT_TRY_ASSIGN(auto definition, request_.catalog->Definition(EditorPaneKind::Toolbox));
            const float width =
                (toolbox->toolboxContextDeckExpanded ? definition.get().preferredExtent.width
                                                     : definition.get().minimumExtent.width) *
                request_.uiScale;
            limits.minimum = width;
            limits.maximum = width;
        }

        if (axis == dgui::DguiDockSplitAxis::Vertical && node.id == scene_preset_nodes::Bottom) {
            if (request_.workTrayOpen) {
                limits.maximum =
                    std::max(limits.minimum, request_.maximumWorkTrayExtent * request_.uiScale);
            } else {
                const float collapsed = request_.collapsedWorkTrayExtent * request_.uiScale;
                limits.minimum = collapsed;
                limits.maximum = collapsed;
            }
        }
        return Result<AxisLimits>::Ok(limits);
    }

    [[nodiscard]] auto Resolve(dgui::DguiDockSemanticNodeId id,
                               dgui::DguiDockSplitAxis queriedAxis) const -> Result<AxisLimits> {
        const auto* node = FindNode(id);
        if (node == nullptr) {
            return InvalidData<AxisLimits>(
                "Scene workspace split references a missing semantic child");
        }
        if (const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&node->content)) {
            return ResolveLeaf(*node, *leaf, queriedAxis);
        }
        const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node->content);
        if (split == nullptr) {
            return InvalidData<AxisLimits>("Scene workspace semantic node has invalid content");
        }
        DUCT_TRY_ASSIGN(auto first, Resolve(split->firstChild, queriedAxis));
        DUCT_TRY_ASSIGN(auto second, Resolve(split->secondChild, queriedAxis));
        return Result<AxisLimits>::Ok(CombineSubtreeLimits(
            first, second, split->axis == queriedAxis,
            split->axis == queriedAxis ? request_.dockSeparatorExtent * request_.uiScale : 0.0F));
    }

    const EditorSceneWorkspaceConstraintRequest& request_;
    std::unordered_map<dgui::DguiDockPaneId, const EditorPaneInstanceState*> panes_;
};

} // namespace

auto BuildEditorSceneWorkspaceConstraints(const EditorSceneWorkspaceConstraintRequest& request)
    -> Result<EditorSceneWorkspaceConstraints> {
    if (request.catalog == nullptr || request.topology == nullptr || request.panes.empty() ||
        !std::isfinite(request.uiScale) || request.uiScale <= 0.0F ||
        !std::isfinite(request.dockSeparatorExtent) || request.dockSeparatorExtent < 0.0F ||
        !std::isfinite(request.collapsedWorkTrayExtent) ||
        request.collapsedWorkTrayExtent <= 0.0F || !std::isfinite(request.maximumWorkTrayExtent) ||
        request.maximumWorkTrayExtent <= 0.0F) {
        return InvalidData<EditorSceneWorkspaceConstraints>(
            "Scene workspace constraints require a catalog, topology, panes, scale, and extents");
    }
    DUCT_TRY(dgui::ValidateDguiDockTopology(*request.topology));
    SceneConstraintResolver resolver(request);
    return resolver.Build();
}

} // namespace duct::editor
