#include "editor_workspace_geometry.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

template <typename Value> [[nodiscard]] auto InvalidGeometry(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto RectIsFinite(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height);
}

[[nodiscard]] auto RectHasPositiveSize(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return RectIsFinite(rect) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] auto ResolveNode(EditorWorkspaceNodeId nodeId,
                               std::span<const EditorWorkspaceNode> nodes)
    -> Result<std::reference_wrapper<const EditorWorkspaceNode>> {
    if (!nodeId.IsValid() || static_cast<std::size_t>(nodeId.Value()) > nodes.size()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceNode>>(
            "Workspace geometry references an unknown node");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceNode>>::Ok(
        std::cref(nodes[static_cast<std::size_t>(nodeId.Value() - 1U)]));
}

[[nodiscard]] auto AppendTreeGeometry(std::span<const EditorWorkspaceNode> nodes,
                                      EditorWorkspaceNodeId nodeId, EditorWorkspaceLogicalRect rect,
                                      float splitterThickness, std::vector<bool>& visited,
                                      EditorWorkspaceTreeGeometry& geometry) -> Result<void> {
    auto nodeResult = ResolveNode(nodeId, nodes);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }

    const auto nodeIndex = static_cast<std::size_t>(nodeId.Value() - 1U);
    if (visited[nodeIndex]) {
        return InvalidGeometry<void>("Workspace geometry tree contains a repeated node");
    }
    visited[nodeIndex] = true;

    geometry.nodes.push_back(EditorWorkspaceNodeGeometry{.nodeId = nodeId, .rect = rect});

    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&nodeResult.Unwrap().get().content);
    if (split == nullptr) {
        return Result<void>::Ok();
    }
    if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry split ratio must be finite and strictly between zero and one");
    }

    const bool isLeftRight = split->axis == EditorWorkspaceSplitAxis::LeftRight;
    if (!isLeftRight && split->axis != EditorWorkspaceSplitAxis::TopBottom) {
        return InvalidGeometry<void>("Workspace geometry split axis is invalid");
    }

    const float axisLength = isLeftRight ? rect.width : rect.height;
    const float availableLength = axisLength - splitterThickness;
    if (!std::isfinite(availableLength) || availableLength <= 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry splitter leaves no positive space for split children");
    }

    const float firstLength = availableLength * split->ratio;
    const float secondLength = availableLength - firstLength;
    if (!std::isfinite(firstLength) || !std::isfinite(secondLength) || firstLength <= 0.0F ||
        secondLength <= 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry split must leave positive space for both children");
    }

    EditorWorkspaceLogicalRect firstRect = rect;
    EditorWorkspaceLogicalRect secondRect = rect;
    EditorWorkspaceLogicalRect splitterRect = rect;
    if (isLeftRight) {
        firstRect.width = firstLength;
        splitterRect.x = rect.x + firstLength;
        splitterRect.width = splitterThickness;
        secondRect.x = splitterRect.x + splitterThickness;
        secondRect.width = secondLength;
    } else {
        firstRect.height = firstLength;
        splitterRect.y = rect.y + firstLength;
        splitterRect.height = splitterThickness;
        secondRect.y = splitterRect.y + splitterThickness;
        secondRect.height = secondLength;
    }
    if (!RectHasPositiveSize(firstRect) || !RectHasPositiveSize(secondRect) ||
        !RectIsFinite(splitterRect)) {
        return InvalidGeometry<void>("Workspace geometry split produced a non-finite rectangle");
    }

    geometry.splitters.push_back(
        EditorWorkspaceSplitterGeometry{.splitNodeId = nodeId, .rect = splitterRect});

    auto firstResult =
        AppendTreeGeometry(nodes, split->first, firstRect, splitterThickness, visited, geometry);
    if (firstResult.IsErr()) {
        return firstResult;
    }
    return AppendTreeGeometry(nodes, split->second, secondRect, splitterThickness, visited,
                              geometry);
}

} // namespace

auto SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                                EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry> {
    if (!RectHasPositiveSize(rootRect)) {
        return InvalidGeometry<EditorWorkspaceTreeGeometry>(
            "Workspace geometry root rectangle must be finite with positive size");
    }
    if (!std::isfinite(splitterThickness) || splitterThickness < 0.0F) {
        return InvalidGeometry<EditorWorkspaceTreeGeometry>(
            "Workspace geometry splitter thickness must be finite and non-negative");
    }

    EditorWorkspaceTreeGeometry geometry;
    std::vector<bool> visited(layout.nodes.Nodes().size(), false);
    auto solved = AppendTreeGeometry(layout.nodes.Nodes(), root, rootRect, splitterThickness,
                                     visited, geometry);
    if (solved.IsErr()) {
        return Result<EditorWorkspaceTreeGeometry>::Err(std::move(solved).TakeError());
    }
    return Result<EditorWorkspaceTreeGeometry>::Ok(std::move(geometry));
}

} // namespace duct::editor
