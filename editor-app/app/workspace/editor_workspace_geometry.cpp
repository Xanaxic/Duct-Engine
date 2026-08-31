#include "editor_workspace_geometry.h"

#include "editor_pane_registry.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr float kLocalTargetSize = 24.0F;
constexpr float kOuterTargetSize = 32.0F;
constexpr float kTargetHitSize = 40.0F;
constexpr float kTargetSpacing = 44.0F;
constexpr float kBottomStripSpanGripWidth = 22.0F;
constexpr float kToolRailWidth = 40.0F;
constexpr float kExpandedToolStationIdealWidth = 320.0F;
constexpr float kExpandedToolStationUsableWidth = 260.0F;
constexpr float kExpandedToolStationEmergencyWidth = 220.0F;
constexpr float kToolStationUsableHeight = 320.0F;
constexpr float kToolStationEmergencyHeight = 180.0F;
constexpr float kInitialSideSplitRatio = 0.5F;

template <typename Value> [[nodiscard]] auto InvalidGeometry(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ResolveSideWidth(const SceneWorkspaceAnchors& anchors, SceneDockEdge edge,
                                    float scale) -> Result<float> {
    if (!std::isfinite(scale) || scale <= 0.0F) {
        return InvalidGeometry<float>("Workspace Side width requires a valid UI scale");
    }
    float rememberedWidth = 0.0F;
    if (edge == SceneDockEdge::Left) {
        rememberedWidth = anchors.leftSideRememberedWidth;
    } else if (edge == SceneDockEdge::Right) {
        rememberedWidth = anchors.rightSideRememberedWidth;
    } else {
        return InvalidGeometry<float>("Workspace Side width requires a horizontal edge");
    }
    if (!std::isfinite(rememberedWidth) || rememberedWidth <= 0.0F) {
        return InvalidGeometry<float>("Workspace Side remembered width is invalid");
    }
    return Result<float>::Ok(rememberedWidth * scale);
}

[[nodiscard]] auto RectIsValid(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] constexpr auto RectRight(const EditorWorkspaceLogicalRect& rect) noexcept -> float {
    return rect.x + rect.width;
}

[[nodiscard]] constexpr auto RectBottom(const EditorWorkspaceLogicalRect& rect) noexcept -> float {
    return rect.y + rect.height;
}

[[nodiscard]] constexpr auto Contains(const EditorWorkspaceLogicalRect& rect,
                                      EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.x <= RectRight(rect) && point.y >= rect.y &&
           point.y <= RectBottom(rect);
}

[[nodiscard]] constexpr auto Contains(const EditorWorkspaceLogicalRect& outer,
                                      const EditorWorkspaceLogicalRect& inner) noexcept -> bool {
    return inner.x >= outer.x && inner.y >= outer.y && RectRight(inner) <= RectRight(outer) &&
           RectBottom(inner) <= RectBottom(outer);
}

[[nodiscard]] constexpr auto Overlaps(const EditorWorkspaceLogicalRect& first,
                                      const EditorWorkspaceLogicalRect& second) noexcept -> bool {
    return first.x < RectRight(second) && RectRight(first) > second.x &&
           first.y < RectBottom(second) && RectBottom(first) > second.y;
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), id, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNodeGeometry(const EditorWorkspaceTreeGeometry& geometry,
                                    EditorWorkspaceNodeId id)
    -> const EditorWorkspaceNodeGeometry* {
    const auto found = std::ranges::find(geometry.nodes, id, &EditorWorkspaceNodeGeometry::nodeId);
    return found == geometry.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto MinimumExtent(const EditorWorkspaceSizeContract& contract,
                                 EditorWorkspaceSizeTier tier) noexcept
    -> const EditorWorkspaceLogicalExtent& {
    return tier == EditorWorkspaceSizeTier::UsableMinimum ? contract.usableMinimum
                                                          : contract.emergencyMinimum;
}

[[nodiscard]] auto ScaleExtent(EditorWorkspaceLogicalExtent extent, float scale) noexcept
    -> EditorWorkspaceLogicalExtent {
    return {.width = extent.width * scale, .height = extent.height * scale};
}

[[nodiscard]] auto ScaleContract(const EditorWorkspaceSizeContract& contract, float scale) noexcept
    -> EditorWorkspaceSizeContract {
    return {.ideal = ScaleExtent(contract.ideal, scale),
            .usableMinimum = ScaleExtent(contract.usableMinimum, scale),
            .emergencyMinimum = ScaleExtent(contract.emergencyMinimum, scale)};
}

[[nodiscard]] auto MaximumExtent(EditorWorkspaceLogicalExtent first,
                                 EditorWorkspaceLogicalExtent second) noexcept
    -> EditorWorkspaceLogicalExtent {
    return {.width = std::max(first.width, second.width),
            .height = std::max(first.height, second.height)};
}

[[nodiscard]] auto CombineSplit(EditorWorkspaceSplitAxis axis,
                                const EditorWorkspaceSizeContract& first,
                                const EditorWorkspaceSizeContract& second, float splitterThickness)
    -> EditorWorkspaceSizeContract {
    const auto combine = [axis, splitterThickness](EditorWorkspaceLogicalExtent a,
                                                   EditorWorkspaceLogicalExtent b) {
        if (axis == EditorWorkspaceSplitAxis::LeftRight) {
            return EditorWorkspaceLogicalExtent{.width = a.width + splitterThickness + b.width,
                                                .height = std::max(a.height, b.height)};
        }
        return EditorWorkspaceLogicalExtent{.width = std::max(a.width, b.width),
                                            .height = a.height + splitterThickness + b.height};
    };
    return {.ideal = combine(first.ideal, second.ideal),
            .usableMinimum = combine(first.usableMinimum, second.usableMinimum),
            .emergencyMinimum = combine(first.emergencyMinimum, second.emergencyMinimum)};
}

[[nodiscard]] auto
ResolveNodeContract(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id,
                    const FrozenEditorPaneRegistry& registry,
                    const EditorWorkspaceSizeContract& viewportContract, float splitterThickness,
                    float uiScale, std::vector<bool>& resolving,
                    std::vector<std::optional<EditorWorkspaceSizeContract>>& contracts)
    -> Result<EditorWorkspaceSizeContract> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size()) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry references an unknown node");
    }
    const auto index = static_cast<std::size_t>(id.Value() - 1U);
    if (contracts[index].has_value()) {
        return Result<EditorWorkspaceSizeContract>::Ok(*contracts[index]);
    }
    if (resolving[index]) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry found a cyclic node tree");
    }
    resolving[index] = true;
    const auto* node = FindNode(layout, id);
    if (node == nullptr) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry references an unknown node");
    }

    EditorWorkspaceSizeContract resolved;
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
        resolved = ScaleContract(viewportContract, uiScale);
    } else if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
        if (group->tabs.empty()) {
            return InvalidGeometry<EditorWorkspaceSizeContract>(
                "Workspace geometry cannot solve an empty Pane group");
        }
        bool firstPane = true;
        for (const auto& pane : group->tabs) {
            DUCT_TRY_ASSIGN(auto descriptor, registry.Find(pane));
            const auto paneContract = ScaleContract(descriptor.get().sizeContract, uiScale);
            if (firstPane) {
                resolved = paneContract;
                firstPane = false;
            } else {
                resolved.ideal = MaximumExtent(resolved.ideal, paneContract.ideal);
                resolved.usableMinimum =
                    MaximumExtent(resolved.usableMinimum, paneContract.usableMinimum);
                resolved.emergencyMinimum =
                    MaximumExtent(resolved.emergencyMinimum, paneContract.emergencyMinimum);
            }
        }
    } else {
        const auto& split = std::get<EditorWorkspaceBinarySplit>(node->content);
        if (!IsSplitAxis(split.axis)) {
            return InvalidGeometry<EditorWorkspaceSizeContract>(
                "Workspace geometry found an invalid split axis");
        }
        DUCT_TRY_ASSIGN(auto first,
                        ResolveNodeContract(layout, split.first, registry, viewportContract,
                                            splitterThickness, uiScale, resolving, contracts));
        DUCT_TRY_ASSIGN(auto second,
                        ResolveNodeContract(layout, split.second, registry, viewportContract,
                                            splitterThickness, uiScale, resolving, contracts));
        resolved = CombineSplit(split.axis, first, second, splitterThickness);
    }
    if (!IsValidEditorWorkspaceSizeContract(resolved)) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry produced an invalid node size contract");
    }
    resolving[index] = false;
    contracts[index] = resolved;
    return Result<EditorWorkspaceSizeContract>::Ok(resolved);
}

[[nodiscard]] auto
ResolveRatioMinimum(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id,
                    EditorWorkspaceSizeTier tier,
                    std::span<const std::optional<EditorWorkspaceSizeContract>> contracts,
                    float splitterThickness) -> Result<EditorWorkspaceLogicalExtent> {
    const auto* node = FindNode(layout, id);
    if (node == nullptr) {
        return InvalidGeometry<EditorWorkspaceLogicalExtent>(
            "Workspace ratio minimum references an unknown node");
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
            !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
            return InvalidGeometry<EditorWorkspaceLogicalExtent>(
                "Workspace ratio minimum is missing a node size contract");
        }
        return Result<EditorWorkspaceLogicalExtent>::Ok(
            MinimumExtent(*contracts[static_cast<std::size_t>(id.Value() - 1U)], tier));
    }
    if (!IsSplitAxis(split->axis) || !std::isfinite(split->ratio) || split->ratio <= 0.0F ||
        split->ratio >= 1.0F) {
        return InvalidGeometry<EditorWorkspaceLogicalExtent>(
            "Workspace ratio minimum requires a valid split");
    }

    DUCT_TRY_ASSIGN(auto first,
                    ResolveRatioMinimum(layout, split->first, tier, contracts, splitterThickness));
    DUCT_TRY_ASSIGN(auto second,
                    ResolveRatioMinimum(layout, split->second, tier, contracts, splitterThickness));
    EditorWorkspaceLogicalExtent minimum;
    if (split->axis == EditorWorkspaceSplitAxis::LeftRight) {
        minimum = {
            .width = std::max(first.width / split->ratio, second.width / (1.0F - split->ratio)) +
                     splitterThickness,
            .height = std::max(first.height, second.height),
        };
    } else {
        minimum = {
            .width = std::max(first.width, second.width),
            .height = std::max(first.height / split->ratio, second.height / (1.0F - split->ratio)) +
                      splitterThickness,
        };
    }
    if (!std::isfinite(minimum.width) || !std::isfinite(minimum.height) || minimum.width <= 0.0F ||
        minimum.height <= 0.0F) {
        return InvalidGeometry<EditorWorkspaceLogicalExtent>(
            "Workspace ratio minimum produced an invalid extent");
    }
    return Result<EditorWorkspaceLogicalExtent>::Ok(minimum);
}

[[nodiscard]] auto ContractAt(std::span<const std::optional<EditorWorkspaceSizeContract>> contracts,
                              EditorWorkspaceNodeId id)
    -> Result<std::reference_wrapper<const EditorWorkspaceSizeContract>> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
        !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceSizeContract>>(
            "Workspace geometry is missing a node size contract");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceSizeContract>>::Ok(
        std::cref(*contracts[static_cast<std::size_t>(id.Value() - 1U)]));
}

[[nodiscard]] auto
AppendTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id,
                   EditorWorkspaceLogicalRect rect, float splitterThickness,
                   EditorWorkspaceSizeTier tier,
                   std::span<const std::optional<EditorWorkspaceSizeContract>> contracts,
                   std::vector<bool>& visited, EditorWorkspaceTreeGeometry& geometry,
                   bool collapsedContainer = false) -> Result<bool> {
    if (!RectIsValid(rect) || !id.IsValid() ||
        static_cast<std::size_t>(id.Value()) > visited.size()) {
        return InvalidGeometry<bool>("Workspace tree solve received invalid geometry");
    }
    const auto index = static_cast<std::size_t>(id.Value() - 1U);
    if (visited[index]) {
        return InvalidGeometry<bool>("Workspace tree geometry contains a shared node");
    }
    visited[index] = true;
    geometry.nodes.push_back({.nodeId = id, .rect = rect});
    const auto* node = FindNode(layout, id);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return node == nullptr ? InvalidGeometry<bool>("Workspace tree references an unknown node")
                               : Result<bool>::Ok(true);
    }
    if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
        return InvalidGeometry<bool>("Workspace tree split ratio is invalid");
    }
    if (!IsSplitAxis(split->axis)) {
        return InvalidGeometry<bool>("Workspace tree split axis is invalid");
    }

    const auto axis = collapsedContainer ? EditorWorkspaceSplitAxis::LeftRight : split->axis;
    const float laidSplitter = collapsedContainer ? 0.0F : splitterThickness;
    const float axisLength = axis == EditorWorkspaceSplitAxis::LeftRight ? rect.width : rect.height;
    const float available = axisLength - laidSplitter;
    if (available <= 0.0F) {
        return Result<bool>::Ok(false);
    }
    float firstLength = available * split->ratio;
    if (!collapsedContainer) {
        DUCT_TRY_ASSIGN(auto firstContract, ContractAt(contracts, split->first));
        DUCT_TRY_ASSIGN(auto secondContract, ContractAt(contracts, split->second));
        const auto& firstMinimum = MinimumExtent(firstContract.get(), tier);
        const auto& secondMinimum = MinimumExtent(secondContract.get(), tier);
        const float firstAxis =
            axis == EditorWorkspaceSplitAxis::LeftRight ? firstMinimum.width : firstMinimum.height;
        const float secondAxis = axis == EditorWorkspaceSplitAxis::LeftRight ? secondMinimum.width
                                                                             : secondMinimum.height;
        const float cross = axis == EditorWorkspaceSplitAxis::LeftRight ? rect.height : rect.width;
        const float crossMinimum = axis == EditorWorkspaceSplitAxis::LeftRight
                                       ? std::max(firstMinimum.height, secondMinimum.height)
                                       : std::max(firstMinimum.width, secondMinimum.width);
        if (available < firstAxis + secondAxis || cross < crossMinimum) {
            return Result<bool>::Ok(false);
        }
        firstLength = std::clamp(firstLength, firstAxis, available - secondAxis);
    }
    const float secondLength = available - firstLength;
    EditorWorkspaceLogicalRect firstRect = rect;
    EditorWorkspaceLogicalRect secondRect = rect;
    EditorWorkspaceLogicalRect splitterRect = rect;
    if (axis == EditorWorkspaceSplitAxis::LeftRight) {
        firstRect.width = firstLength;
        splitterRect.x = rect.x + firstLength;
        splitterRect.width = laidSplitter;
        secondRect.x = splitterRect.x + laidSplitter;
        secondRect.width = secondLength;
    } else {
        firstRect.height = firstLength;
        splitterRect.y = rect.y + firstLength;
        splitterRect.height = laidSplitter;
        secondRect.y = splitterRect.y + laidSplitter;
        secondRect.height = secondLength;
    }
    if (!collapsedContainer) {
        geometry.splitters.push_back({.splitNodeId = id, .rect = splitterRect});
    }
    DUCT_TRY_ASSIGN(const bool firstAvailable,
                    AppendTreeGeometry(layout, split->first, firstRect, splitterThickness, tier,
                                       contracts, visited, geometry, collapsedContainer));
    if (!firstAvailable) {
        return Result<bool>::Ok(false);
    }
    return AppendTreeGeometry(layout, split->second, secondRect, splitterThickness, tier, contracts,
                              visited, geometry, collapsedContainer);
}

using TreeGeometryCandidate =
    std::variant<EditorWorkspaceTreeGeometry, EditorWorkspaceCandidateUnavailable>;

[[nodiscard]] auto SolveTree(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                             EditorWorkspaceLogicalRect rect, float splitterThickness,
                             EditorWorkspaceSizeTier tier,
                             std::span<const std::optional<EditorWorkspaceSizeContract>> contracts,
                             bool collapsedContainer = false) -> Result<TreeGeometryCandidate> {
    EditorWorkspaceTreeGeometry geometry;
    std::vector<bool> visited(layout.nodes.Nodes().size(), false);
    DUCT_TRY_ASSIGN(const bool available,
                    AppendTreeGeometry(layout, root, rect, splitterThickness, tier, contracts,
                                       visited, geometry, collapsedContainer));
    if (!available) {
        return Result<TreeGeometryCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }
    return Result<TreeGeometryCandidate>::Ok(std::move(geometry));
}

void AppendGeometry(EditorWorkspaceTreeGeometry& destination, EditorWorkspaceTreeGeometry source) {
    destination.nodes.insert(destination.nodes.end(), std::make_move_iterator(source.nodes.begin()),
                             std::make_move_iterator(source.nodes.end()));
    destination.splitters.insert(destination.splitters.end(),
                                 std::make_move_iterator(source.splitters.begin()),
                                 std::make_move_iterator(source.splitters.end()));
}

[[nodiscard]] auto ToolStationContract(const EditorWorkspaceToolStationState& station,
                                       EditorWorkspaceLogicalRect workspace, float scale)
    -> EditorWorkspaceSizeContract {
    const float rail = kToolRailWidth * scale;
    return {
        .ideal = {.width =
                      station.contextDeckExpanded ? kExpandedToolStationIdealWidth * scale : rail,
                  .height = workspace.height},
        .usableMinimum = {.width = station.contextDeckExpanded
                                       ? kExpandedToolStationUsableWidth * scale
                                       : rail,
                          .height = kToolStationUsableHeight * scale},
        .emergencyMinimum = {.width = station.contextDeckExpanded
                                          ? kExpandedToolStationEmergencyWidth * scale
                                          : rail,
                             .height = kToolStationEmergencyHeight * scale},
    };
}

[[nodiscard]] constexpr auto CoverageIncludesLeft(EditorBottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == EditorBottomStripCoverage::LeftAndMain ||
           coverage == EditorBottomStripCoverage::Full;
}

[[nodiscard]] constexpr auto CoverageIncludesRight(EditorBottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == EditorBottomStripCoverage::MainAndRight ||
           coverage == EditorBottomStripCoverage::Full;
}

struct SolvedShell {
    EditorWorkspaceLogicalRect mainWorkArea;
    std::optional<EditorWorkspaceLogicalRect> toolStation;
    std::optional<EditorWorkspaceLogicalRect> leftSide;
    std::optional<EditorWorkspaceLogicalRect> rightSide;
    std::optional<EditorWorkspaceLogicalRect> bottomStrip;
    std::vector<EditorWorkspaceShellSplitterGeometry> splitters;
    EditorWorkspaceShellExtentRanges ranges;
};

using ShellCandidate = std::variant<SolvedShell, EditorWorkspaceCandidateUnavailable>;

[[nodiscard]] auto SolveShell(const EditorWorkspaceGeometryRequest& request,
                              std::span<const std::optional<EditorWorkspaceSizeContract>> contracts)
    -> Result<ShellCandidate> {
    const float scale = request.uiScale.Value();
    DUCT_TRY_ASSIGN(auto mainContract, ContractAt(contracts, request.anchors.mainWorkAreaRoot));
    const auto& mainMinimum = MinimumExtent(mainContract.get(), request.sizeTier);
    EditorWorkspaceLogicalRect center = request.workspaceRect;
    SolvedShell solved;

    const bool toolVisible = request.toolStation.visible;
    const auto toolContract =
        ToolStationContract(request.toolStation, request.workspaceRect, scale);
    const float toolMinimum =
        toolVisible ? MinimumExtent(toolContract, request.sizeTier).width : 0.0F;

    const bool hasLeft = request.anchors.leftSideRoot.has_value();
    const bool hasRight = request.anchors.rightSideRoot.has_value();
    float leftMinimum = 0.0F;
    float rightMinimum = 0.0F;
    if (hasLeft) {
        DUCT_TRY_ASSIGN(auto contract, ContractAt(contracts, *request.anchors.leftSideRoot));
        leftMinimum = MinimumExtent(contract.get(), request.sizeTier).width;
    }
    if (hasRight) {
        DUCT_TRY_ASSIGN(auto contract, ContractAt(contracts, *request.anchors.rightSideRoot));
        rightMinimum = MinimumExtent(contract.get(), request.sizeTier).width;
    }
    const float shellSplitterWidth =
        static_cast<float>(static_cast<unsigned>(hasLeft) + static_cast<unsigned>(hasRight)) *
        request.splitterThickness;
    const float hardSideBudget =
        request.workspaceRect.width - shellSplitterWidth - toolMinimum - mainMinimum.width;
    if (hardSideBudget < leftMinimum + rightMinimum) {
        return Result<ShellCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }

    DUCT_TRY_ASSIGN(auto mainRatioMinimum,
                    ResolveRatioMinimum(request.layout, request.anchors.mainWorkAreaRoot,
                                        request.sizeTier, contracts, request.splitterThickness));
    float leftRatioMinimum = leftMinimum;
    float rightRatioMinimum = rightMinimum;
    if (hasLeft) {
        DUCT_TRY_ASSIGN(auto minimum, ResolveRatioMinimum(
                                          request.layout, *request.anchors.leftSideRoot,
                                          request.sizeTier, contracts, request.splitterThickness));
        leftRatioMinimum = std::max(leftMinimum, minimum.width);
    }
    if (hasRight) {
        DUCT_TRY_ASSIGN(auto minimum, ResolveRatioMinimum(
                                          request.layout, *request.anchors.rightSideRoot,
                                          request.sizeTier, contracts, request.splitterThickness));
        rightRatioMinimum = std::max(rightMinimum, minimum.width);
    }

    float mainReservedWidth = mainMinimum.width;
    float leftWidth = leftMinimum;
    float rightWidth = rightMinimum;
    const float ratioMinimumWidth = mainRatioMinimum.width + leftRatioMinimum + rightRatioMinimum +
                                    shellSplitterWidth + toolMinimum;
    if (ratioMinimumWidth <= request.workspaceRect.width) {
        mainReservedWidth = mainRatioMinimum.width;
        leftWidth = leftRatioMinimum;
        rightWidth = rightRatioMinimum;
    }

    const float sideBudget =
        request.workspaceRect.width - shellSplitterWidth - toolMinimum - mainReservedWidth;
    float remainingSideBudget = sideBudget - leftWidth - rightWidth;
    if (remainingSideBudget < -0.01F) {
        return Result<ShellCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }
    remainingSideBudget = std::max(0.0F, remainingSideBudget);

    float leftPreference = leftWidth;
    float rightPreference = rightWidth;
    if (hasLeft) {
        DUCT_TRY_ASSIGN(auto remembered,
                        ResolveSideWidth(request.anchors, SceneDockEdge::Left, scale));
        leftPreference = std::max(leftWidth, remembered);
    }
    if (hasRight) {
        DUCT_TRY_ASSIGN(auto remembered,
                        ResolveSideWidth(request.anchors, SceneDockEdge::Right, scale));
        rightPreference = std::max(rightWidth, remembered);
    }
    const float leftPreferenceGrowth = leftPreference - leftWidth;
    const float rightPreferenceGrowth = rightPreference - rightWidth;
    const float totalPreferenceGrowth = leftPreferenceGrowth + rightPreferenceGrowth;
    if (totalPreferenceGrowth <= remainingSideBudget) {
        leftWidth = leftPreference;
        rightWidth = rightPreference;
    } else if (totalPreferenceGrowth > 0.0F) {
        leftWidth += remainingSideBudget * leftPreferenceGrowth / totalPreferenceGrowth;
        rightWidth += remainingSideBudget * rightPreferenceGrowth / totalPreferenceGrowth;
    }

    if (toolVisible) {
        const float maximumToolWidth =
            center.width - shellSplitterWidth - leftWidth - rightWidth - mainReservedWidth;
        const auto& toolMin = MinimumExtent(toolContract, request.sizeTier);
        if (maximumToolWidth < toolMin.width) {
            return Result<ShellCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
        }
        const float toolWidth =
            std::clamp(toolContract.ideal.width, toolMin.width, maximumToolWidth);
        solved.toolStation = EditorWorkspaceLogicalRect{
            .x = center.x,
            .y = center.y,
            .width = toolWidth,
            .height = center.height,
        };
        center.x += toolWidth;
        center.width -= toolWidth;
    }

    if (hasLeft) {
        solved.leftSide = EditorWorkspaceLogicalRect{.x = center.x,
                                                     .y = request.workspaceRect.y,
                                                     .width = leftWidth,
                                                     .height = request.workspaceRect.height};
        solved.ranges.leftSideWidth = {
            .minimum = leftMinimum,
            .maximum = hardSideBudget - rightWidth,
        };
        solved.splitters.push_back({
            .splitter = EditorWorkspaceShellSplitter::LeftSide,
            .rect = {.x = RectRight(*solved.leftSide),
                     .y = request.workspaceRect.y,
                     .width = request.splitterThickness,
                     .height = request.workspaceRect.height},
        });
        center.x += leftWidth + request.splitterThickness;
        center.width -= leftWidth + request.splitterThickness;
    }
    if (hasRight) {
        solved.rightSide = EditorWorkspaceLogicalRect{
            .x = RectRight(request.workspaceRect) - rightWidth,
            .y = request.workspaceRect.y,
            .width = rightWidth,
            .height = request.workspaceRect.height,
        };
        solved.ranges.rightSideWidth = {
            .minimum = rightMinimum,
            .maximum = hardSideBudget - leftWidth,
        };
        solved.splitters.push_back({
            .splitter = EditorWorkspaceShellSplitter::RightSide,
            .rect = {.x = solved.rightSide->x - request.splitterThickness,
                     .y = request.workspaceRect.y,
                     .width = request.splitterThickness,
                     .height = request.workspaceRect.height},
        });
        center.width -= rightWidth + request.splitterThickness;
    }

    solved.mainWorkArea = center;

    if (request.anchors.bottomStrip.root.has_value()) {
        const auto& strip = request.anchors.bottomStrip;
        DUCT_TRY_ASSIGN(auto stripContract, ContractAt(contracts, *strip.root));
        const bool includeLeft = CoverageIncludesLeft(strip.coverage);
        const bool includeRight = CoverageIncludesRight(strip.coverage);
        const bool includeTool = includeLeft && solved.toolStation.has_value();
        const float left = includeLeft ? request.workspaceRect.x : solved.mainWorkArea.x;
        const float right = includeRight && solved.rightSide.has_value()
                                ? RectRight(*solved.rightSide)
                                : RectRight(solved.mainWorkArea);
        const float stripWidth = right - left;
        const auto& stripMinimumContract = MinimumExtent(stripContract.get(), request.sizeTier);
        const float stripMinimum =
            strip.collapsed ? request.paneTabHeight : stripMinimumContract.height;
        float maximum =
            request.workspaceRect.height - request.splitterThickness - mainMinimum.height;
        if (includeTool) {
            maximum = std::min(maximum, request.workspaceRect.height - request.splitterThickness -
                                            MinimumExtent(toolContract, request.sizeTier).height);
        }
        if (includeLeft && request.anchors.leftSideRoot.has_value()) {
            DUCT_TRY_ASSIGN(auto leftContract,
                            ContractAt(contracts, *request.anchors.leftSideRoot));
            maximum =
                std::min(maximum, request.workspaceRect.height - request.splitterThickness -
                                      MinimumExtent(leftContract.get(), request.sizeTier).height);
        }
        if (includeRight && request.anchors.rightSideRoot.has_value()) {
            DUCT_TRY_ASSIGN(auto rightContract,
                            ContractAt(contracts, *request.anchors.rightSideRoot));
            maximum =
                std::min(maximum, request.workspaceRect.height - request.splitterThickness -
                                      MinimumExtent(rightContract.get(), request.sizeTier).height);
        }
        if (maximum < stripMinimum || stripWidth < stripMinimumContract.width) {
            return Result<ShellCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
        }
        const float desired =
            strip.collapsed ? request.paneTabHeight : strip.rememberedHeight * scale;
        const float stripHeight = std::clamp(desired, stripMinimum, maximum);
        solved.ranges.bottomStripHeight =
            EditorWorkspaceShellExtentRange{.minimum = stripMinimum, .maximum = maximum};
        solved.bottomStrip = EditorWorkspaceLogicalRect{
            .x = left,
            .y = RectBottom(request.workspaceRect) - stripHeight,
            .width = stripWidth,
            .height = stripHeight,
        };
        solved.splitters.push_back({
            .splitter = EditorWorkspaceShellSplitter::BottomStrip,
            .rect = {.x = left,
                     .y = solved.bottomStrip->y - request.splitterThickness,
                     .width = stripWidth,
                     .height = request.splitterThickness},
        });
        solved.mainWorkArea.height -= stripHeight + request.splitterThickness;
        if (includeTool) {
            solved.toolStation->height -= stripHeight + request.splitterThickness;
        }
        if (includeLeft && solved.leftSide.has_value()) {
            solved.leftSide->height -= stripHeight + request.splitterThickness;
        }
        if (includeRight && solved.rightSide.has_value()) {
            solved.rightSide->height -= stripHeight + request.splitterThickness;
        }
        for (auto& splitter : solved.splitters) {
            if ((splitter.splitter == EditorWorkspaceShellSplitter::LeftSide && includeLeft) ||
                (splitter.splitter == EditorWorkspaceShellSplitter::RightSide && includeRight)) {
                splitter.rect.height -= stripHeight + request.splitterThickness;
            }
        }
    }
    return Result<ShellCandidate>::Ok(std::move(solved));
}

[[nodiscard]] auto CenteredRect(float x, float y, float extent) noexcept
    -> EditorWorkspaceLogicalRect {
    return {.x = x - extent * 0.5F, .y = y - extent * 0.5F, .width = extent, .height = extent};
}

[[nodiscard]] auto TargetScope(const EditorWorkspaceGeometry& geometry,
                               const SceneDockTarget& target)
    -> Result<EditorWorkspaceLogicalRect> {
    if (const auto* pane = std::get_if<SceneDockPaneTarget>(&target)) {
        const auto* node = FindNodeGeometry(geometry.tree, pane->paneGroup);
        return node == nullptr ? InvalidGeometry<EditorWorkspaceLogicalRect>(
                                     "Dock target Pane is absent from geometry")
                               : Result<EditorWorkspaceLogicalRect>::Ok(node->rect);
    }
    if (std::holds_alternative<SceneDockEdgeTarget>(target)) {
        return Result<EditorWorkspaceLogicalRect>::Ok(geometry.scopes.viewportDockHost);
    }
    return InvalidGeometry<EditorWorkspaceLogicalRect>("Dock target type is unknown");
}

[[nodiscard]] auto AxisForPlacement(SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitAxis> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right) {
        return Result<EditorWorkspaceSplitAxis>::Ok(EditorWorkspaceSplitAxis::LeftRight);
    }
    if (placement == SceneDockPlacement::Top || placement == SceneDockPlacement::Bottom) {
        return Result<EditorWorkspaceSplitAxis>::Ok(EditorWorkspaceSplitAxis::TopBottom);
    }
    return InvalidGeometry<EditorWorkspaceSplitAxis>("Tab placement does not create a split");
}

[[nodiscard]] constexpr auto IsBefore(SceneDockPlacement placement) noexcept -> bool {
    return placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top;
}

[[nodiscard]] auto ParentSplit(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId child)
    -> std::optional<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindGroupContainingPane(const EditorWorkspaceLayout& layout,
                                           const EditorPaneStableKey& pane)
    -> const EditorWorkspacePaneGroup* {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return group;
        }
    }
    return nullptr;
}

[[nodiscard]] auto AxisMinimum(const EditorWorkspaceSizeContract& contract,
                               EditorWorkspaceSplitAxis axis, EditorWorkspaceSizeTier tier) noexcept
    -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == EditorWorkspaceSplitAxis::LeftRight ? minimum.width : minimum.height;
}

[[nodiscard]] auto AxisCrossMinimum(const EditorWorkspaceSizeContract& contract,
                                    EditorWorkspaceSplitAxis axis,
                                    EditorWorkspaceSizeTier tier) noexcept -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == EditorWorkspaceSplitAxis::LeftRight ? minimum.height : minimum.width;
}

[[nodiscard]] auto AxisLength(const EditorWorkspaceLogicalRect& rect,
                              EditorWorkspaceSplitAxis axis) noexcept -> float {
    return axis == EditorWorkspaceSplitAxis::LeftRight ? rect.width : rect.height;
}

[[nodiscard]] auto AxisCrossLength(const EditorWorkspaceLogicalRect& rect,
                                   EditorWorkspaceSplitAxis axis) noexcept -> float {
    return axis == EditorWorkspaceSplitAxis::LeftRight ? rect.height : rect.width;
}

[[nodiscard]] auto CollectSameAxisTiles(const EditorWorkspaceLayout& layout,
                                        EditorWorkspaceNodeId nodeId, EditorWorkspaceSplitAxis axis,
                                        std::vector<EditorWorkspaceNodeId>& tiles) -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return InvalidGeometry<void>("Dock preview aligned run references an unknown node");
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr || split->axis != axis) {
        tiles.push_back(nodeId);
        return Result<void>::Ok();
    }
    DUCT_TRY(CollectSameAxisTiles(layout, split->first, axis, tiles));
    return CollectSameAxisTiles(layout, split->second, axis, tiles);
}

[[nodiscard]] auto
CollectSameAxisSplits(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId,
                      EditorWorkspaceSplitAxis axis, std::vector<EditorWorkspaceNodeId>& splits)
    -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return InvalidGeometry<void>("Dock preview aligned run references an unknown node");
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr || split->axis != axis) {
        return Result<void>::Ok();
    }
    splits.push_back(nodeId);
    DUCT_TRY(CollectSameAxisSplits(layout, split->first, axis, splits));
    return CollectSameAxisSplits(layout, split->second, axis, splits);
}

} // namespace

auto SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                                EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry> {
    if (!RectIsValid(rootRect) || !std::isfinite(splitterThickness) || splitterThickness < 0.0F) {
        return InvalidGeometry<EditorWorkspaceTreeGeometry>(
            "Workspace tree geometry requires a positive rectangle and splitter thickness");
    }
    std::vector<std::optional<EditorWorkspaceSizeContract>> unconstrained(
        layout.nodes.Nodes().size(),
        EditorWorkspaceSizeContract{.ideal = {.width = 1.0F, .height = 1.0F},
                                    .usableMinimum = {.width = 1.0F, .height = 1.0F},
                                    .emergencyMinimum = {.width = 1.0F, .height = 1.0F}});
    DUCT_TRY_ASSIGN(auto candidate,
                    SolveTree(layout, root, rootRect, splitterThickness,
                              EditorWorkspaceSizeTier::EmergencyMinimum, unconstrained));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(candidate)) {
        return InvalidGeometry<EditorWorkspaceTreeGeometry>(
            "Workspace tree geometry cannot satisfy its active size constraints");
    }
    return Result<EditorWorkspaceTreeGeometry>::Ok(
        std::move(std::get<EditorWorkspaceTreeGeometry>(candidate)));
}

auto SolveWorkspaceCandidateGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometryCandidate> {
    if (!RectIsValid(request.workspaceRect) || !std::isfinite(request.splitterThickness) ||
        request.splitterThickness < 0.0F || !std::isfinite(request.paneTabHeight) ||
        request.paneTabHeight <= 0.0F ||
        !IsValidEditorWorkspaceSizeContract(request.viewportSizeContract) ||
        !IsSizeTier(request.sizeTier)) {
        return InvalidGeometry<EditorWorkspaceGeometryCandidate>(
            "Workspace geometry request is invalid");
    }
    DUCT_TRY(ValidateSceneWorkspacePolicy(request.layout, request.anchors, request.paneRegistry));
    const auto roots = SceneWorkspaceProductRoots(request.anchors);
    std::vector<bool> resolving(request.layout.nodes.Nodes().size(), false);
    std::vector<std::optional<EditorWorkspaceSizeContract>> contracts(
        request.layout.nodes.Nodes().size());
    for (const auto root : roots) {
        DUCT_TRY_ASSIGN(auto ignored,
                        ResolveNodeContract(request.layout, root, request.paneRegistry,
                                            request.viewportSizeContract, request.splitterThickness,
                                            request.uiScale.Value(), resolving, contracts));
        (void)ignored;
    }
    for (const auto& floating : request.layout.floatingRoots) {
        DUCT_TRY_ASSIGN(auto ignored,
                        ResolveNodeContract(request.layout, floating.root, request.paneRegistry,
                                            request.viewportSizeContract, request.splitterThickness,
                                            request.uiScale.Value(), resolving, contracts));
        (void)ignored;
    }
    DUCT_TRY_ASSIGN(auto shellCandidate, SolveShell(request, contracts));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(shellCandidate)) {
        return Result<EditorWorkspaceGeometryCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }
    auto shell = std::move(std::get<SolvedShell>(shellCandidate));

    EditorWorkspaceTreeGeometry tree;
    DUCT_TRY_ASSIGN(auto mainCandidate,
                    SolveTree(request.layout, request.anchors.mainWorkAreaRoot, shell.mainWorkArea,
                              request.splitterThickness, request.sizeTier, contracts));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(mainCandidate)) {
        return Result<EditorWorkspaceGeometryCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }
    AppendGeometry(tree, std::move(std::get<EditorWorkspaceTreeGeometry>(mainCandidate)));
    if (request.anchors.leftSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto leftCandidate,
                        SolveTree(request.layout, *request.anchors.leftSideRoot, *shell.leftSide,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(leftCandidate)) {
            return Result<EditorWorkspaceGeometryCandidate>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<EditorWorkspaceTreeGeometry>(leftCandidate)));
    }
    if (request.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto rightCandidate,
                        SolveTree(request.layout, *request.anchors.rightSideRoot, *shell.rightSide,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(rightCandidate)) {
            return Result<EditorWorkspaceGeometryCandidate>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<EditorWorkspaceTreeGeometry>(rightCandidate)));
    }
    if (request.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto stripCandidate,
                        SolveTree(request.layout, *request.anchors.bottomStrip.root,
                                  *shell.bottomStrip, request.splitterThickness, request.sizeTier,
                                  contracts, request.anchors.bottomStrip.collapsed));
        if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(stripCandidate)) {
            return Result<EditorWorkspaceGeometryCandidate>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<EditorWorkspaceTreeGeometry>(stripCandidate)));
    }
    for (const auto& floating : request.layout.floatingRoots) {
        DUCT_TRY_ASSIGN(auto floatingCandidate,
                        SolveTree(request.layout, floating.root, floating.logicalRect,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(floatingCandidate)) {
            return Result<EditorWorkspaceGeometryCandidate>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<EditorWorkspaceTreeGeometry>(floatingCandidate)));
    }

    const auto* viewport = FindNodeGeometry(tree, request.anchors.viewportLeaf);
    if (viewport == nullptr) {
        return InvalidGeometry<EditorWorkspaceGeometryCandidate>(
            "Workspace geometry did not solve the viewport leaf");
    }
    std::optional<EditorWorkspaceLogicalRect> grip;
    std::optional<EditorWorkspaceLogicalRect> collapse;
    if (shell.bottomStrip.has_value()) {
        const float width = kBottomStripSpanGripWidth * request.uiScale.Value();
        if (shell.bottomStrip->width >= width * 2.0F &&
            shell.bottomStrip->height >= request.paneTabHeight) {
            collapse = EditorWorkspaceLogicalRect{.x = RectRight(*shell.bottomStrip) - width,
                                                  .y = shell.bottomStrip->y,
                                                  .width = width,
                                                  .height = request.paneTabHeight};
            grip = EditorWorkspaceLogicalRect{.x = collapse->x - width,
                                              .y = collapse->y,
                                              .width = width,
                                              .height = request.paneTabHeight};
        }
    }

    EditorWorkspaceGeometry geometry{
        .tree = std::move(tree),
        .shellSplitters = std::move(shell.splitters),
        .scopes = {.workspace = request.workspaceRect,
                   .viewport = viewport->rect,
                   .viewportDockHost = viewport->rect,
                   .mainWorkArea = shell.mainWorkArea,
                   .leftSide = shell.leftSide,
                   .rightSide = shell.rightSide,
                   .toolStation = shell.toolStation,
                   .bottomStrip = shell.bottomStrip,
                   .bottomStripSpanGrip = grip,
                   .bottomStripCollapse = collapse},
        .shellExtentRanges = shell.ranges,
        .viewportSizeContract = request.viewportSizeContract,
        .splitterThickness = request.splitterThickness,
        .paneTabHeight = request.paneTabHeight,
        .uiScale = request.uiScale,
        .sizeTier = request.sizeTier,
    };
    for (std::size_t index = 0; index < contracts.size(); ++index) {
        if (contracts[index].has_value()) {
            geometry.nodeSizeContracts.push_back(
                {.nodeId = EditorWorkspaceNodeId{static_cast<std::uint32_t>(index + 1U)},
                 .contract = *contracts[index]});
        }
    }
    return Result<EditorWorkspaceGeometryCandidate>::Ok(std::move(geometry));
}

auto SolveWorkspaceGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometry> {
    DUCT_TRY_ASSIGN(auto candidate, SolveWorkspaceCandidateGeometry(request));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(candidate)) {
        return InvalidGeometry<EditorWorkspaceGeometry>(
            "Workspace geometry cannot satisfy its active size constraints");
    }
    return Result<EditorWorkspaceGeometry>::Ok(
        std::move(std::get<EditorWorkspaceGeometry>(candidate)));
}

auto ResolveWorkspaceDockTargets(const EditorWorkspaceGeometry& geometry,
                                 std::span<const SceneDockTarget> publishedTargets)
    -> Result<std::vector<EditorWorkspaceDockTargetGeometry>> {
    std::vector<EditorWorkspaceDockTargetGeometry> targets;
    if (publishedTargets.empty()) {
        return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok(std::move(targets));
    }
    std::optional<EditorWorkspaceLogicalRect> commonScope;
    const float scale = geometry.uiScale.Value();
    const float hitSize = kTargetHitSize * scale;
    for (const auto& target : publishedTargets) {
        DUCT_TRY_ASSIGN(auto scope, TargetScope(geometry, target));
        if (!commonScope.has_value()) {
            commonScope = scope;
        } else if (*commonScope != scope) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock targets must share one literal leaf scope");
        }
        const auto placement = DockPlacement(target);
        if (!placement.has_value()) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock target placement is invalid");
        }
        float centerX = scope.x + scope.width * 0.5F;
        float centerY = scope.y + scope.height * 0.5F;
        if (const auto* edge = std::get_if<SceneDockEdgeTarget>(&target)) {
            if (!IsDockScope(edge->scope)) {
                return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                    "Dock target scope is invalid");
            }
            const float distance =
                kTargetSpacing * scale * (edge->scope == SceneDockScope::Local ? 1.0F : 2.0F);
            if (edge->edge == SceneDockEdge::Left) {
                centerX -= distance;
            } else if (edge->edge == SceneDockEdge::Right) {
                centerX += distance;
            } else {
                centerY += distance;
            }
        } else {
            switch (*placement) {
            case SceneDockPlacement::Left:
                centerX -= kTargetSpacing * scale;
                break;
            case SceneDockPlacement::Right:
                centerX += kTargetSpacing * scale;
                break;
            case SceneDockPlacement::Top:
                centerY -= kTargetSpacing * scale;
                break;
            case SceneDockPlacement::Bottom:
                centerY += kTargetSpacing * scale;
                break;
            case SceneDockPlacement::Tab:
                break;
            }
        }
        const auto* edge = std::get_if<SceneDockEdgeTarget>(&target);
        const float visibleSize =
            (edge != nullptr && edge->scope == SceneDockScope::Outer ? kOuterTargetSize
                                                                     : kLocalTargetSize) *
            scale;
        const auto visibleRect = CenteredRect(centerX, centerY, visibleSize);
        const auto hitRect = CenteredRect(centerX, centerY, hitSize);
        if (!Contains(scope, hitRect)) {
            return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
        }
        if (std::ranges::any_of(targets, [&](const auto& existing) {
                return Overlaps(existing.hitRect, hitRect);
            })) {
            return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
        }
        targets.push_back(
            {.target = target, .visibleRect = visibleRect, .hitRect = hitRect, .enabled = true});
    }
    return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveBottomStripCoverageTargets(
    const EditorWorkspaceGeometry& geometry,
    std::span<const EditorBottomStripCoverage> publishedCoverages)
    -> Result<std::vector<EditorBottomStripCoverageTargetGeometry>> {
    std::vector<EditorBottomStripCoverageTargetGeometry> targets;
    if (publishedCoverages.empty() || !geometry.scopes.bottomStripSpanGrip.has_value()) {
        return Result<std::vector<EditorBottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
    }
    const auto& grip = *geometry.scopes.bottomStripSpanGrip;
    const float scale = geometry.uiScale.Value();
    const float visibleSize = kOuterTargetSize * scale;
    const float hitSize = kTargetHitSize * scale;
    const float hitHalfExtent = hitSize * 0.5F;
    const float centerDistance = kTargetSpacing * scale;
    const float groupHalfWidth =
        (static_cast<float>(publishedCoverages.size() - 1U) * centerDistance) * 0.5F +
        hitHalfExtent;
    const auto& workspace = geometry.scopes.workspace;
    if (workspace.width < groupHalfWidth * 2.0F || workspace.height < hitHalfExtent * 2.0F) {
        return Result<std::vector<EditorBottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
    }
    const float workspaceRight = workspace.x + workspace.width;
    const float workspaceBottom = workspace.y + workspace.height;
    const float groupCenterX = std::clamp(grip.x + grip.width * 0.5F, workspace.x + groupHalfWidth,
                                          workspaceRight - groupHalfWidth);
    const float centerY = std::clamp(grip.y - centerDistance * 0.5F, workspace.y + hitHalfExtent,
                                     workspaceBottom - hitHalfExtent);
    for (std::size_t index = 0; index < publishedCoverages.size(); ++index) {
        const auto coverage = publishedCoverages[index];
        if (!IsBottomStripCoverage(coverage)) {
            return InvalidGeometry<std::vector<EditorBottomStripCoverageTargetGeometry>>(
                "Bottom Strip coverage target is invalid");
        }
        const float centerX =
            groupCenterX + (static_cast<float>(index) -
                            static_cast<float>(publishedCoverages.size() - 1U) * 0.5F) *
                               centerDistance;
        targets.push_back({.coverage = coverage,
                           .visibleRect = CenteredRect(centerX, centerY, visibleSize),
                           .hitRect = CenteredRect(centerX, centerY, hitSize),
                           .enabled = true});
    }
    return Result<std::vector<EditorBottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveWorkspaceSplitRatio(const EditorWorkspaceSplitRatioRequest& request) -> Result<float> {
    if (!IsSizeTier(request.sizeTier)) {
        return InvalidGeometry<float>("Workspace split resize size tier is invalid");
    }
    const auto* node = FindNode(request.layout, request.splitNode);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    const auto* rootGeometry = FindNodeGeometry(request.geometry.tree, request.splitNode);
    if (split == nullptr || rootGeometry == nullptr) {
        return InvalidGeometry<float>("Workspace split resize target is invalid");
    }
    const auto firstContract = std::ranges::find(request.geometry.nodeSizeContracts, split->first,
                                                 &EditorWorkspaceNodeSizeContract::nodeId);
    const auto secondContract = std::ranges::find(request.geometry.nodeSizeContracts, split->second,
                                                  &EditorWorkspaceNodeSizeContract::nodeId);
    if (firstContract == request.geometry.nodeSizeContracts.end() ||
        secondContract == request.geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<float>("Workspace split resize lacks child size contracts");
    }
    const bool horizontal = split->axis == EditorWorkspaceSplitAxis::LeftRight;
    const float available = (horizontal ? rootGeometry->rect.width : rootGeometry->rect.height) -
                            request.geometry.splitterThickness;
    const float pointer = horizontal ? request.pointer.x - rootGeometry->rect.x
                                     : request.pointer.y - rootGeometry->rect.y;
    const auto& firstMin = MinimumExtent(firstContract->contract, request.sizeTier);
    const auto& secondMin = MinimumExtent(secondContract->contract, request.sizeTier);
    const float minimum = horizontal ? firstMin.width : firstMin.height;
    const float maximum = available - (horizontal ? secondMin.width : secondMin.height);
    if (maximum < minimum) {
        return InvalidGeometry<float>("Workspace split cannot satisfy child minimums");
    }
    return Result<float>::Ok(std::clamp(pointer, minimum, maximum) / available);
}

auto ResolveWorkspaceShellExtent(const EditorWorkspaceShellResizeRequest& request)
    -> Result<float> {
    const EditorWorkspaceShellExtentRange* range = nullptr;
    float raw = 0.0F;
    if (request.splitter == EditorWorkspaceShellSplitter::LeftSide) {
        if (request.geometry.shellExtentRanges.leftSideWidth.has_value()) {
            range = &*request.geometry.shellExtentRanges.leftSideWidth;
        }
        raw = request.pointer.x - request.geometry.scopes.workspace.x;
    } else if (request.splitter == EditorWorkspaceShellSplitter::RightSide) {
        if (request.geometry.shellExtentRanges.rightSideWidth.has_value()) {
            range = &*request.geometry.shellExtentRanges.rightSideWidth;
        }
        raw = RectRight(request.geometry.scopes.workspace) - request.pointer.x;
    } else if (request.splitter == EditorWorkspaceShellSplitter::BottomStrip) {
        if (request.geometry.shellExtentRanges.bottomStripHeight.has_value()) {
            range = &*request.geometry.shellExtentRanges.bottomStripHeight;
        }
        raw = RectBottom(request.geometry.scopes.workspace) - request.pointer.y;
    } else {
        return InvalidGeometry<float>("Workspace shell splitter identity is invalid");
    }
    if (range == nullptr || range->maximum < range->minimum) {
        return InvalidGeometry<float>("Workspace shell splitter is unavailable");
    }
    return Result<float>::Ok(std::clamp(raw, range->minimum, range->maximum));
}

auto ResolveWorkspaceSideWidth(const SceneWorkspaceAnchors& anchors,
                               const EditorWorkspaceGeometry& geometry, SceneDockEdge edge)
    -> Result<float> {
    return ResolveSideWidth(anchors, edge, geometry.uiScale.Value());
}

auto ResolveWorkspaceSidePreferredWidth(const SceneWorkspaceAnchors& anchors,
                                        const EditorWorkspaceGeometry& geometry, SceneDockEdge edge,
                                        const EditorWorkspaceSizeContract& columnContract)
    -> Result<float> {
    DUCT_TRY_ASSIGN(const float rememberedWidth,
                    ResolveWorkspaceSideWidth(anchors, geometry, edge));
    const float columnMinimum = MinimumExtent(columnContract, geometry.sizeTier).width;
    if (!std::isfinite(columnMinimum) || columnMinimum <= 0.0F) {
        return InvalidGeometry<float>("Workspace Side column minimum is invalid");
    }
    return Result<float>::Ok(std::max(rememberedWidth, columnMinimum));
}

namespace {

[[nodiscard]] auto
PlanSplit(const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId targetNode,
          const EditorWorkspaceSizeContract& movingContract, SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* targetGeometry = FindNodeGeometry(geometry.tree, targetNode);
    const auto targetContract = std::ranges::find(geometry.nodeSizeContracts, targetNode,
                                                  &EditorWorkspaceNodeSizeContract::nodeId);
    if (targetGeometry == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<EditorWorkspaceSplitCandidate>("Workspace split target is unsolved");
    }
    const bool horizontal = axis == EditorWorkspaceSplitAxis::LeftRight;
    const float available =
        (horizontal ? targetGeometry->rect.width : targetGeometry->rect.height) -
        geometry.splitterThickness;
    const auto& targetMinimum = MinimumExtent(targetContract->contract, geometry.sizeTier);
    const auto& movingMinimum = MinimumExtent(movingContract, geometry.sizeTier);
    const float targetAxis = horizontal ? targetMinimum.width : targetMinimum.height;
    const float movingAxis = horizontal ? movingMinimum.width : movingMinimum.height;
    if (!std::isfinite(available) || available < targetAxis + movingAxis) {
        return Result<EditorWorkspaceSplitCandidate>::Ok(EditorWorkspaceCandidateUnavailable{});
    }
    const bool incomingFirst = IsBefore(placement);
    const float firstMinimum = incomingFirst ? movingAxis : targetAxis;
    const float secondMinimum = incomingFirst ? targetAxis : movingAxis;
    const float firstLength = std::clamp(available * 0.5F, firstMinimum, available - secondMinimum);
    return Result<EditorWorkspaceSplitCandidate>::Ok(EditorWorkspaceSplitPlan{
        .targetNode = targetNode,
        .axis = axis,
        .firstChildRatio = firstLength / available,
    });
}

} // namespace

auto ResolveWorkspaceEdgeSplit(const EditorWorkspaceEdgeSplitRequest& request)
    -> Result<EditorWorkspaceSplitCandidate> {
    const SceneDockTarget target{request.target};
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return InvalidGeometry<EditorWorkspaceSplitCandidate>("Edge split placement is invalid");
    }
    EditorWorkspaceNodeId targetNode;
    if (!IsDockScope(request.target.scope)) {
        return InvalidGeometry<EditorWorkspaceSplitCandidate>("Edge split scope is invalid");
    }
    if (request.target.scope == SceneDockScope::Local) {
        targetNode = request.anchors.viewportLeaf;
    } else if (const auto* outerRoot = DockOuterRoot(request.anchors, request.target.edge);
               outerRoot != nullptr && outerRoot->has_value()) {
        targetNode = **outerRoot;
    } else {
        return InvalidGeometry<EditorWorkspaceSplitCandidate>(
            "Outer edge split requires an existing container");
    }
    // Side capacity belongs to the complete Candidate because its shell and Main tree may reflow.
    if (request.target.edge == SceneDockEdge::Left || request.target.edge == SceneDockEdge::Right) {
        return Result<EditorWorkspaceSplitCandidate>::Ok(EditorWorkspaceSplitPlan{
            .targetNode = targetNode,
            .axis = EditorWorkspaceSplitAxis::LeftRight,
            .firstChildRatio = kInitialSideSplitRatio,
        });
    }
    EditorWorkspaceSizeContract movingContract;
    if (request.moveEntireGroup) {
        const auto found =
            std::ranges::find(request.geometry.nodeSizeContracts, request.sourceGroup,
                              &EditorWorkspaceNodeSizeContract::nodeId);
        if (found == request.geometry.nodeSizeContracts.end()) {
            return InvalidGeometry<EditorWorkspaceSplitCandidate>(
                "Edge split source group is unsolved");
        }
        movingContract = found->contract;
    } else {
        DUCT_TRY_ASSIGN(auto movingDescriptor, request.paneRegistry.Find(request.movingPane));
        movingContract =
            ScaleContract(movingDescriptor.get().sizeContract, request.geometry.uiScale.Value());
    }
    return PlanSplit(request.geometry, targetNode, movingContract, *placement);
}

auto ResolveWorkspaceDetachedSplit(const EditorWorkspaceGeometry& geometry,
                                   const FrozenEditorPaneRegistry& paneRegistry,
                                   const EditorPaneStableKey& movingPane,
                                   EditorWorkspaceNodeId targetGroup, SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitPlan> {
    DUCT_TRY_ASSIGN(auto movingDescriptor, paneRegistry.Find(movingPane));
    const auto movingContract =
        ScaleContract(movingDescriptor.get().sizeContract, geometry.uiScale.Value());
    DUCT_TRY_ASSIGN(auto candidate, PlanSplit(geometry, targetGroup, movingContract, placement));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(candidate)) {
        return InvalidGeometry<EditorWorkspaceSplitPlan>(
            "Workspace split cannot satisfy Pane minimums");
    }
    return Result<EditorWorkspaceSplitPlan>::Ok(
        std::move(std::get<EditorWorkspaceSplitPlan>(candidate)));
}

auto ResolveWorkspaceEqualPaneSplit(const EditorWorkspaceLayout& layout,
                                    const EditorWorkspaceGeometry& geometry,
                                    const FrozenEditorPaneRegistry& paneRegistry,
                                    const EditorPaneStableKey& movingPane,
                                    EditorWorkspaceNodeId targetGroup, SceneDockPlacement placement,
                                    bool moveEntireSourceGroup)
    -> Result<EditorWorkspaceEqualPaneSplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* target = FindNodeGeometry(geometry.tree, targetGroup);
    const auto targetContract = std::ranges::find(geometry.nodeSizeContracts, targetGroup,
                                                  &EditorWorkspaceNodeSizeContract::nodeId);
    if (target == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplitCandidate>(
            "Equal Pane split target is absent from solved geometry");
    }

    DUCT_TRY_ASSIGN(auto movingDescriptor, paneRegistry.Find(movingPane));
    const auto* sourceGroup = FindGroupContainingPane(layout, movingPane);
    if (sourceGroup == nullptr) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplitCandidate>(
            "Equal Pane split requires the moving Pane to belong to a group");
    }

    auto movingContract =
        ScaleContract(movingDescriptor.get().sizeContract, geometry.uiScale.Value());
    float movingMinimum = AxisMinimum(movingContract, axis, geometry.sizeTier);
    float movingCrossMinimum = AxisCrossMinimum(movingContract, axis, geometry.sizeTier);
    if (moveEntireSourceGroup) {
        for (const auto& pane : sourceGroup->tabs) {
            DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
            const auto paneContract =
                ScaleContract(descriptor.get().sizeContract, geometry.uiScale.Value());
            movingMinimum =
                std::max(movingMinimum, AxisMinimum(paneContract, axis, geometry.sizeTier));
            movingCrossMinimum = std::max(movingCrossMinimum,
                                          AxisCrossMinimum(paneContract, axis, geometry.sizeTier));
        }
    }

    const float available = AxisLength(target->rect, axis) - geometry.splitterThickness;
    const float targetMinimum = AxisMinimum(targetContract->contract, axis, geometry.sizeTier);
    const float targetCrossMinimum =
        AxisCrossMinimum(targetContract->contract, axis, geometry.sizeTier);
    if (!std::isfinite(available) || available <= 0.0F ||
        AxisCrossLength(target->rect, axis) < std::max(movingCrossMinimum, targetCrossMinimum)) {
        return Result<EditorWorkspaceEqualPaneSplitCandidate>::Ok(
            EditorWorkspaceCandidateUnavailable{});
    }

    const float equalAvailable = 2.0F * std::max(movingMinimum, targetMinimum);
    EditorWorkspaceEqualPaneSplit plan{
        .axis = axis,
        .leafPlacement = IsBefore(placement) ? EditorWorkspaceSplitPlacement::Before
                                             : EditorWorkspaceSplitPlacement::After,
        .leafTarget = targetGroup,
        .firstChildRatio = 0.5F,
        .requiredAxisLength = equalAvailable + geometry.splitterThickness,
    };
    if (available >= equalAvailable) {
        return Result<EditorWorkspaceEqualPaneSplitCandidate>::Ok(plan);
    }

    auto current = targetGroup;
    while (const auto parentId = ParentSplit(layout, current)) {
        const auto* parentNode = FindNode(layout, *parentId);
        const auto* parent = parentNode == nullptr
                                 ? nullptr
                                 : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return InvalidGeometry<EditorWorkspaceEqualPaneSplitCandidate>(
                "Equal Pane split found an invalid ancestor");
        }
        if (parent->axis == axis) {
            plan.requiresAlignedAncestorReflow = true;
            return Result<EditorWorkspaceEqualPaneSplitCandidate>::Ok(plan);
        }
        current = *parentId;
    }
    if (axis == EditorWorkspaceSplitAxis::LeftRight) {
        plan.requiresAlignedAncestorReflow = true;
        return Result<EditorWorkspaceEqualPaneSplitCandidate>::Ok(plan);
    }
    return Result<EditorWorkspaceEqualPaneSplitCandidate>::Ok(
        EditorWorkspaceCandidateUnavailable{});
}

auto ResolveWorkspaceDockPreviewGeometry(const EditorWorkspaceLayout& candidate,
                                         const EditorWorkspaceGeometry& candidateGeometry,
                                         EditorWorkspaceNodeId incomingGroup)
    -> Result<EditorWorkspaceDockPreviewGeometry> {
    const auto* incoming = FindNodeGeometry(candidateGeometry.tree, incomingGroup);
    if (incoming == nullptr || !RectIsValid(incoming->rect)) {
        return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
            "Dock preview incoming group is absent from geometry");
    }
    EditorWorkspaceDockPreviewGeometry preview{.affectedRect = incoming->rect,
                                               .incomingRect = incoming->rect};
    auto runRoot = incomingGroup;
    std::optional<EditorWorkspaceSplitAxis> runAxis;
    while (const auto parentId = ParentSplit(candidate, runRoot)) {
        const auto* parentNode = FindNode(candidate, *parentId);
        const auto* parent = parentNode == nullptr
                                 ? nullptr
                                 : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
                "Dock preview found an invalid parent split");
        }
        if (!runAxis.has_value()) {
            runAxis = parent->axis;
        } else if (parent->axis != *runAxis) {
            break;
        }
        runRoot = *parentId;
    }
    if (!runAxis.has_value() || runRoot == incomingGroup) {
        return Result<EditorWorkspaceDockPreviewGeometry>::Ok(std::move(preview));
    }

    const auto* affectedGeometry = FindNodeGeometry(candidateGeometry.tree, runRoot);
    if (affectedGeometry == nullptr || !RectIsValid(affectedGeometry->rect)) {
        return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
            "Dock preview aligned run is absent from solved geometry");
    }
    preview.affectedRect = affectedGeometry->rect;
    preview.splitterAxis = runAxis;

    std::vector<EditorWorkspaceNodeId> tiles;
    DUCT_TRY(CollectSameAxisTiles(candidate, runRoot, *runAxis, tiles));
    for (const auto tile : tiles) {
        if (tile == incomingGroup) {
            continue;
        }
        const auto* tileGeometry = FindNodeGeometry(candidateGeometry.tree, tile);
        if (tileGeometry == nullptr || !RectIsValid(tileGeometry->rect)) {
            return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
                "Dock preview aligned run has an unsolved neighbor");
        }
        preview.neighborRects.push_back(tileGeometry->rect);
    }

    std::vector<EditorWorkspaceNodeId> splits;
    DUCT_TRY(CollectSameAxisSplits(candidate, runRoot, *runAxis, splits));
    for (const auto splitId : splits) {
        const auto splitter = std::ranges::find(candidateGeometry.tree.splitters, splitId,
                                                &EditorWorkspaceSplitterGeometry::splitNodeId);
        if (splitter == candidateGeometry.tree.splitters.end() || !RectIsValid(splitter->rect)) {
            return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
                "Dock preview aligned run has an unsolved splitter");
        }
        preview.splitterRects.push_back(splitter->rect);
    }
    return Result<EditorWorkspaceDockPreviewGeometry>::Ok(std::move(preview));
}

} // namespace duct::editor
