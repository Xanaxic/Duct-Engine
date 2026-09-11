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

namespace duct::editor::workspace {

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

[[nodiscard]] auto RectIsValid(const LogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] constexpr auto RectRight(const LogicalRect& rect) noexcept -> float {
    return rect.x + rect.width;
}

[[nodiscard]] constexpr auto RectBottom(const LogicalRect& rect) noexcept -> float {
    return rect.y + rect.height;
}

[[nodiscard]] constexpr auto Contains(const LogicalRect& outer, const LogicalRect& inner) noexcept
    -> bool {
    return inner.x >= outer.x && inner.y >= outer.y && RectRight(inner) <= RectRight(outer) &&
           RectBottom(inner) <= RectBottom(outer);
}

[[nodiscard]] constexpr auto Overlaps(const LogicalRect& first, const LogicalRect& second) noexcept
    -> bool {
    return first.x < RectRight(second) && RectRight(first) > second.x &&
           first.y < RectBottom(second) && RectBottom(first) > second.y;
}

[[nodiscard]] auto FindNode(const Layout& layout, NodeId id) -> const Node* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), id, &Node::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNodeGeometry(const TreeGeometry& geometry, NodeId id)
    -> const NodeGeometry* {
    const auto found = std::ranges::find(geometry.nodes, id, &NodeGeometry::nodeId);
    return found == geometry.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto MinimumExtent(const SizeContract& contract, SizeTier tier) noexcept
    -> const LogicalExtent& {
    return tier == SizeTier::UsableMinimum ? contract.usableMinimum : contract.emergencyMinimum;
}

[[nodiscard]] auto ScaleExtent(LogicalExtent extent, float scale) noexcept -> LogicalExtent {
    return {.width = extent.width * scale, .height = extent.height * scale};
}

[[nodiscard]] auto ScaleContract(const SizeContract& contract, float scale) noexcept
    -> SizeContract {
    return {.ideal = ScaleExtent(contract.ideal, scale),
            .usableMinimum = ScaleExtent(contract.usableMinimum, scale),
            .emergencyMinimum = ScaleExtent(contract.emergencyMinimum, scale)};
}

[[nodiscard]] auto MaximumExtent(LogicalExtent first, LogicalExtent second) noexcept
    -> LogicalExtent {
    return {.width = std::max(first.width, second.width),
            .height = std::max(first.height, second.height)};
}

[[nodiscard]] auto CombineSplit(SplitAxis axis, const SizeContract& first,
                                const SizeContract& second, float splitterThickness)
    -> SizeContract {
    const auto combine = [axis, splitterThickness](LogicalExtent a, LogicalExtent b) {
        if (axis == SplitAxis::LeftRight) {
            return LogicalExtent{.width = a.width + splitterThickness + b.width,
                                 .height = std::max(a.height, b.height)};
        }
        return LogicalExtent{.width = std::max(a.width, b.width),
                             .height = a.height + splitterThickness + b.height};
    };
    return {.ideal = combine(first.ideal, second.ideal),
            .usableMinimum = combine(first.usableMinimum, second.usableMinimum),
            .emergencyMinimum = combine(first.emergencyMinimum, second.emergencyMinimum)};
}

[[nodiscard]] auto
ResolveNodeContract(const Layout& layout, NodeId id, const FrozenPaneRegistry& registry,
                    const SizeContract& viewportContract, float splitterThickness, float uiScale,
                    std::vector<bool>& resolving,
                    std::vector<std::optional<SizeContract>>& contracts) -> Result<SizeContract> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size()) {
        return InvalidGeometry<SizeContract>("Workspace geometry references an unknown node");
    }
    const auto index = static_cast<std::size_t>(id.Value() - 1U);
    if (contracts[index].has_value()) {
        return Result<SizeContract>::Ok(*contracts[index]);
    }
    if (resolving[index]) {
        return InvalidGeometry<SizeContract>("Workspace geometry found a cyclic node tree");
    }
    resolving[index] = true;
    const auto* node = FindNode(layout, id);
    if (node == nullptr) {
        return InvalidGeometry<SizeContract>("Workspace geometry references an unknown node");
    }

    SizeContract resolved;
    if (std::holds_alternative<ViewportLeaf>(node->content)) {
        resolved = ScaleContract(viewportContract, uiScale);
    } else if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
        if (group->tabs.empty()) {
            return InvalidGeometry<SizeContract>(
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
        const auto& split = std::get<BinarySplit>(node->content);
        if (!IsSplitAxis(split.axis)) {
            return InvalidGeometry<SizeContract>("Workspace geometry found an invalid split axis");
        }
        DUCT_TRY_ASSIGN(auto first,
                        ResolveNodeContract(layout, split.first, registry, viewportContract,
                                            splitterThickness, uiScale, resolving, contracts));
        DUCT_TRY_ASSIGN(auto second,
                        ResolveNodeContract(layout, split.second, registry, viewportContract,
                                            splitterThickness, uiScale, resolving, contracts));
        resolved = CombineSplit(split.axis, first, second, splitterThickness);
    }
    if (!IsValidSizeContract(resolved)) {
        return InvalidGeometry<SizeContract>(
            "Workspace geometry produced an invalid node size contract");
    }
    resolving[index] = false;
    contracts[index] = resolved;
    return Result<SizeContract>::Ok(resolved);
}

[[nodiscard]] auto ResolveRatioMinimum(const Layout& layout, NodeId id, SizeTier tier,
                                       std::span<const std::optional<SizeContract>> contracts,
                                       float splitterThickness) -> Result<LogicalExtent> {
    const auto* node = FindNode(layout, id);
    if (node == nullptr) {
        return InvalidGeometry<LogicalExtent>("Workspace ratio minimum references an unknown node");
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr) {
        if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
            !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
            return InvalidGeometry<LogicalExtent>(
                "Workspace ratio minimum is missing a node size contract");
        }
        return Result<LogicalExtent>::Ok(
            MinimumExtent(*contracts[static_cast<std::size_t>(id.Value() - 1U)], tier));
    }
    if (!IsSplitAxis(split->axis) || !std::isfinite(split->ratio) || split->ratio <= 0.0F ||
        split->ratio >= 1.0F) {
        return InvalidGeometry<LogicalExtent>("Workspace ratio minimum requires a valid split");
    }

    DUCT_TRY_ASSIGN(auto first,
                    ResolveRatioMinimum(layout, split->first, tier, contracts, splitterThickness));
    DUCT_TRY_ASSIGN(auto second,
                    ResolveRatioMinimum(layout, split->second, tier, contracts, splitterThickness));
    LogicalExtent minimum;
    if (split->axis == SplitAxis::LeftRight) {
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
        return InvalidGeometry<LogicalExtent>("Workspace ratio minimum produced an invalid extent");
    }
    return Result<LogicalExtent>::Ok(minimum);
}

[[nodiscard]] auto ContractAt(std::span<const std::optional<SizeContract>> contracts, NodeId id)
    -> Result<std::reference_wrapper<const SizeContract>> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
        !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
        return InvalidGeometry<std::reference_wrapper<const SizeContract>>(
            "Workspace geometry is missing a node size contract");
    }
    return Result<std::reference_wrapper<const SizeContract>>::Ok(
        std::cref(*contracts[static_cast<std::size_t>(id.Value() - 1U)]));
}

[[nodiscard]] auto AppendTreeGeometry(const Layout& layout, NodeId id, LogicalRect rect,
                                      float splitterThickness, SizeTier tier,
                                      std::span<const std::optional<SizeContract>> contracts,
                                      std::vector<bool>& visited, TreeGeometry& geometry,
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
    const auto* split = node == nullptr ? nullptr : std::get_if<BinarySplit>(&node->content);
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

    const auto axis = collapsedContainer ? SplitAxis::LeftRight : split->axis;
    const float laidSplitter = collapsedContainer ? 0.0F : splitterThickness;
    const float axisLength = axis == SplitAxis::LeftRight ? rect.width : rect.height;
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
            axis == SplitAxis::LeftRight ? firstMinimum.width : firstMinimum.height;
        const float secondAxis =
            axis == SplitAxis::LeftRight ? secondMinimum.width : secondMinimum.height;
        const float cross = axis == SplitAxis::LeftRight ? rect.height : rect.width;
        const float crossMinimum = axis == SplitAxis::LeftRight
                                       ? std::max(firstMinimum.height, secondMinimum.height)
                                       : std::max(firstMinimum.width, secondMinimum.width);
        if (available < firstAxis + secondAxis || cross < crossMinimum) {
            return Result<bool>::Ok(false);
        }
        firstLength = std::clamp(firstLength, firstAxis, available - secondAxis);
    }
    const float secondLength = available - firstLength;
    LogicalRect firstRect = rect;
    LogicalRect secondRect = rect;
    LogicalRect splitterRect = rect;
    if (axis == SplitAxis::LeftRight) {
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

using TreeGeometryCandidate = std::variant<TreeGeometry, CandidateUnavailable>;

[[nodiscard]] auto SolveTree(const Layout& layout, NodeId root, LogicalRect rect,
                             float splitterThickness, SizeTier tier,
                             std::span<const std::optional<SizeContract>> contracts,
                             bool collapsedContainer = false) -> Result<TreeGeometryCandidate> {
    TreeGeometry geometry;
    std::vector<bool> visited(layout.nodes.Nodes().size(), false);
    DUCT_TRY_ASSIGN(const bool available,
                    AppendTreeGeometry(layout, root, rect, splitterThickness, tier, contracts,
                                       visited, geometry, collapsedContainer));
    if (!available) {
        return Result<TreeGeometryCandidate>::Ok(CandidateUnavailable{});
    }
    return Result<TreeGeometryCandidate>::Ok(std::move(geometry));
}

void AppendGeometry(TreeGeometry& destination, TreeGeometry source) {
    destination.nodes.insert(destination.nodes.end(), std::make_move_iterator(source.nodes.begin()),
                             std::make_move_iterator(source.nodes.end()));
    destination.splitters.insert(destination.splitters.end(),
                                 std::make_move_iterator(source.splitters.begin()),
                                 std::make_move_iterator(source.splitters.end()));
}

[[nodiscard]] auto ToolStationContract(const ToolStationState& station, LogicalRect workspace,
                                       float scale) -> SizeContract {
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

[[nodiscard]] constexpr auto CoverageIncludesLeft(BottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == BottomStripCoverage::LeftAndMain ||
           coverage == BottomStripCoverage::Full;
}

[[nodiscard]] constexpr auto CoverageIncludesRight(BottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == BottomStripCoverage::MainAndRight ||
           coverage == BottomStripCoverage::Full;
}

struct SolvedShell {
    LogicalRect mainWorkArea;
    std::optional<LogicalRect> toolStation;
    std::optional<LogicalRect> leftSide;
    std::optional<LogicalRect> rightSide;
    std::optional<LogicalRect> bottomStrip;
    std::vector<ShellSplitterGeometry> splitters;
    ShellExtentRanges ranges;
};

using ShellCandidate = std::variant<SolvedShell, CandidateUnavailable>;

[[nodiscard]] auto SolveShell(const GeometryRequest& request,
                              std::span<const std::optional<SizeContract>> contracts)
    -> Result<ShellCandidate> {
    const float scale = request.uiScale.Value();
    DUCT_TRY_ASSIGN(auto mainContract, ContractAt(contracts, request.anchors.mainWorkAreaRoot));
    const auto& mainMinimum = MinimumExtent(mainContract.get(), request.sizeTier);
    LogicalRect center = request.workspaceRect;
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
        return Result<ShellCandidate>::Ok(CandidateUnavailable{});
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
        return Result<ShellCandidate>::Ok(CandidateUnavailable{});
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
            return Result<ShellCandidate>::Ok(CandidateUnavailable{});
        }
        const float toolWidth =
            std::clamp(toolContract.ideal.width, toolMin.width, maximumToolWidth);
        solved.toolStation = LogicalRect{
            .x = center.x,
            .y = center.y,
            .width = toolWidth,
            .height = center.height,
        };
        center.x += toolWidth;
        center.width -= toolWidth;
    }

    if (hasLeft) {
        solved.leftSide = LogicalRect{.x = center.x,
                                      .y = request.workspaceRect.y,
                                      .width = leftWidth,
                                      .height = request.workspaceRect.height};
        solved.ranges.leftSideWidth = {
            .minimum = leftMinimum,
            .maximum = hardSideBudget - rightWidth,
        };
        solved.splitters.push_back({
            .splitter = ShellSplitter::LeftSide,
            .rect = {.x = RectRight(*solved.leftSide),
                     .y = request.workspaceRect.y,
                     .width = request.splitterThickness,
                     .height = request.workspaceRect.height},
        });
        center.x += leftWidth + request.splitterThickness;
        center.width -= leftWidth + request.splitterThickness;
    }
    if (hasRight) {
        solved.rightSide = LogicalRect{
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
            .splitter = ShellSplitter::RightSide,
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
            return Result<ShellCandidate>::Ok(CandidateUnavailable{});
        }
        const float desired =
            strip.collapsed ? request.paneTabHeight : strip.rememberedHeight * scale;
        const float stripHeight = std::clamp(desired, stripMinimum, maximum);
        solved.ranges.bottomStripHeight =
            ShellExtentRange{.minimum = stripMinimum, .maximum = maximum};
        solved.bottomStrip = LogicalRect{
            .x = left,
            .y = RectBottom(request.workspaceRect) - stripHeight,
            .width = stripWidth,
            .height = stripHeight,
        };
        solved.splitters.push_back({
            .splitter = ShellSplitter::BottomStrip,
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
            if ((splitter.splitter == ShellSplitter::LeftSide && includeLeft) ||
                (splitter.splitter == ShellSplitter::RightSide && includeRight)) {
                splitter.rect.height -= stripHeight + request.splitterThickness;
            }
        }
    }
    return Result<ShellCandidate>::Ok(std::move(solved));
}

[[nodiscard]] auto CenteredRect(float x, float y, float extent) noexcept -> LogicalRect {
    return {.x = x - extent * 0.5F, .y = y - extent * 0.5F, .width = extent, .height = extent};
}

[[nodiscard]] auto TargetScope(const Geometry& geometry, const SceneDockTarget& target)
    -> Result<LogicalRect> {
    if (const auto* pane = std::get_if<SceneDockPaneTarget>(&target)) {
        const auto* node = FindNodeGeometry(geometry.tree, pane->paneGroup);
        return node == nullptr
                   ? InvalidGeometry<LogicalRect>("Dock target Pane is absent from geometry")
                   : Result<LogicalRect>::Ok(node->rect);
    }
    if (std::holds_alternative<SceneDockEdgeTarget>(target)) {
        return Result<LogicalRect>::Ok(geometry.scopes.viewportDockHost);
    }
    return InvalidGeometry<LogicalRect>("Dock target type is unknown");
}

[[nodiscard]] auto AxisForPlacement(SceneDockPlacement placement) -> Result<SplitAxis> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right) {
        return Result<SplitAxis>::Ok(SplitAxis::LeftRight);
    }
    if (placement == SceneDockPlacement::Top || placement == SceneDockPlacement::Bottom) {
        return Result<SplitAxis>::Ok(SplitAxis::TopBottom);
    }
    return InvalidGeometry<SplitAxis>("Tab placement does not create a split");
}

[[nodiscard]] constexpr auto IsBefore(SceneDockPlacement placement) noexcept -> bool {
    return placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top;
}

[[nodiscard]] auto ParentSplit(const Layout& layout, NodeId child) -> std::optional<NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<BinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindGroupContainingPane(const Layout& layout, const PaneStableKey& pane)
    -> const PaneGroup* {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<PaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return group;
        }
    }
    return nullptr;
}

[[nodiscard]] auto AxisMinimum(const SizeContract& contract, SplitAxis axis, SizeTier tier) noexcept
    -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == SplitAxis::LeftRight ? minimum.width : minimum.height;
}

[[nodiscard]] auto AxisCrossMinimum(const SizeContract& contract, SplitAxis axis,
                                    SizeTier tier) noexcept -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == SplitAxis::LeftRight ? minimum.height : minimum.width;
}

[[nodiscard]] auto AxisLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float {
    return axis == SplitAxis::LeftRight ? rect.width : rect.height;
}

[[nodiscard]] auto AxisCrossLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float {
    return axis == SplitAxis::LeftRight ? rect.height : rect.width;
}

[[nodiscard]] auto CollectSameAxisTiles(const Layout& layout, NodeId nodeId, SplitAxis axis,
                                        std::vector<NodeId>& tiles) -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return InvalidGeometry<void>("Dock preview aligned run references an unknown node");
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr || split->axis != axis) {
        tiles.push_back(nodeId);
        return Result<void>::Ok();
    }
    DUCT_TRY(CollectSameAxisTiles(layout, split->first, axis, tiles));
    return CollectSameAxisTiles(layout, split->second, axis, tiles);
}

[[nodiscard]] auto CollectSameAxisSplits(const Layout& layout, NodeId nodeId, SplitAxis axis,
                                         std::vector<NodeId>& splits) -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return InvalidGeometry<void>("Dock preview aligned run references an unknown node");
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr || split->axis != axis) {
        return Result<void>::Ok();
    }
    splits.push_back(nodeId);
    DUCT_TRY(CollectSameAxisSplits(layout, split->first, axis, splits));
    return CollectSameAxisSplits(layout, split->second, axis, splits);
}

} // namespace

auto SolveTreeGeometry(const Layout& layout, NodeId root, LogicalRect rootRect,
                       float splitterThickness) -> Result<TreeGeometry> {
    if (!RectIsValid(rootRect) || !std::isfinite(splitterThickness) || splitterThickness < 0.0F) {
        return InvalidGeometry<TreeGeometry>(
            "Workspace tree geometry requires a positive rectangle and splitter thickness");
    }
    std::vector<std::optional<SizeContract>> unconstrained(
        layout.nodes.Nodes().size(),
        SizeContract{.ideal = {.width = 1.0F, .height = 1.0F},
                     .usableMinimum = {.width = 1.0F, .height = 1.0F},
                     .emergencyMinimum = {.width = 1.0F, .height = 1.0F}});
    DUCT_TRY_ASSIGN(auto candidate, SolveTree(layout, root, rootRect, splitterThickness,
                                              SizeTier::EmergencyMinimum, unconstrained));
    if (std::holds_alternative<CandidateUnavailable>(candidate)) {
        return InvalidGeometry<TreeGeometry>(
            "Workspace tree geometry cannot satisfy its active size constraints");
    }
    return Result<TreeGeometry>::Ok(std::move(std::get<TreeGeometry>(candidate)));
}

auto SolveCandidateGeometry(const GeometryRequest& request) -> Result<GeometryCandidate> {
    if (!RectIsValid(request.workspaceRect) || !std::isfinite(request.splitterThickness) ||
        request.splitterThickness < 0.0F || !std::isfinite(request.paneTabHeight) ||
        request.paneTabHeight <= 0.0F || !IsValidSizeContract(request.viewportSizeContract) ||
        !IsSizeTier(request.sizeTier)) {
        return InvalidGeometry<GeometryCandidate>("Workspace geometry request is invalid");
    }
    DUCT_TRY(ValidateSceneWorkspacePolicy(request.layout, request.anchors, request.paneRegistry));
    const auto roots = SceneWorkspaceProductRoots(request.anchors);
    std::vector<bool> resolving(request.layout.nodes.Nodes().size(), false);
    std::vector<std::optional<SizeContract>> contracts(request.layout.nodes.Nodes().size());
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
    if (std::holds_alternative<CandidateUnavailable>(shellCandidate)) {
        return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
    }
    auto shell = std::move(std::get<SolvedShell>(shellCandidate));

    TreeGeometry tree;
    DUCT_TRY_ASSIGN(auto mainCandidate,
                    SolveTree(request.layout, request.anchors.mainWorkAreaRoot, shell.mainWorkArea,
                              request.splitterThickness, request.sizeTier, contracts));
    if (std::holds_alternative<CandidateUnavailable>(mainCandidate)) {
        return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
    }
    AppendGeometry(tree, std::move(std::get<TreeGeometry>(mainCandidate)));
    if (request.anchors.leftSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto leftCandidate,
                        SolveTree(request.layout, *request.anchors.leftSideRoot, *shell.leftSide,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<CandidateUnavailable>(leftCandidate)) {
            return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<TreeGeometry>(leftCandidate)));
    }
    if (request.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto rightCandidate,
                        SolveTree(request.layout, *request.anchors.rightSideRoot, *shell.rightSide,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<CandidateUnavailable>(rightCandidate)) {
            return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<TreeGeometry>(rightCandidate)));
    }
    if (request.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto stripCandidate,
                        SolveTree(request.layout, *request.anchors.bottomStrip.root,
                                  *shell.bottomStrip, request.splitterThickness, request.sizeTier,
                                  contracts, request.anchors.bottomStrip.collapsed));
        if (std::holds_alternative<CandidateUnavailable>(stripCandidate)) {
            return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<TreeGeometry>(stripCandidate)));
    }
    for (const auto& floating : request.layout.floatingRoots) {
        DUCT_TRY_ASSIGN(auto floatingCandidate,
                        SolveTree(request.layout, floating.root, floating.logicalRect,
                                  request.splitterThickness, request.sizeTier, contracts));
        if (std::holds_alternative<CandidateUnavailable>(floatingCandidate)) {
            return Result<GeometryCandidate>::Ok(CandidateUnavailable{});
        }
        AppendGeometry(tree, std::move(std::get<TreeGeometry>(floatingCandidate)));
    }

    const auto* viewport = FindNodeGeometry(tree, request.anchors.viewportLeaf);
    if (viewport == nullptr) {
        return InvalidGeometry<GeometryCandidate>(
            "Workspace geometry did not solve the viewport leaf");
    }
    std::optional<LogicalRect> grip;
    std::optional<LogicalRect> collapse;
    if (shell.bottomStrip.has_value()) {
        const float width = kBottomStripSpanGripWidth * request.uiScale.Value();
        if (shell.bottomStrip->width >= width * 2.0F &&
            shell.bottomStrip->height >= request.paneTabHeight) {
            collapse = LogicalRect{.x = RectRight(*shell.bottomStrip) - width,
                                   .y = shell.bottomStrip->y,
                                   .width = width,
                                   .height = request.paneTabHeight};
            grip = LogicalRect{.x = collapse->x - width,
                               .y = collapse->y,
                               .width = width,
                               .height = request.paneTabHeight};
        }
    }

    Geometry geometry{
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
                {.nodeId = NodeId{static_cast<std::uint32_t>(index + 1U)},
                 .contract = *contracts[index]});
        }
    }
    return Result<GeometryCandidate>::Ok(std::move(geometry));
}

auto SolveGeometry(const GeometryRequest& request) -> Result<Geometry> {
    DUCT_TRY_ASSIGN(auto candidate, SolveCandidateGeometry(request));
    if (std::holds_alternative<CandidateUnavailable>(candidate)) {
        return InvalidGeometry<Geometry>(
            "Workspace geometry cannot satisfy its active size constraints");
    }
    return Result<Geometry>::Ok(std::move(std::get<Geometry>(candidate)));
}

auto ResolveDockTargets(const Geometry& geometry, std::span<const SceneDockTarget> publishedTargets)
    -> Result<std::vector<DockTargetGeometry>> {
    std::vector<DockTargetGeometry> targets;
    if (publishedTargets.empty()) {
        return Result<std::vector<DockTargetGeometry>>::Ok(std::move(targets));
    }
    std::optional<LogicalRect> commonScope;
    const float scale = geometry.uiScale.Value();
    const float hitSize = kTargetHitSize * scale;
    for (const auto& target : publishedTargets) {
        DUCT_TRY_ASSIGN(auto scope, TargetScope(geometry, target));
        if (!commonScope.has_value()) {
            commonScope = scope;
        } else if (*commonScope != scope) {
            return InvalidGeometry<std::vector<DockTargetGeometry>>(
                "Dock targets must share one literal leaf scope");
        }
        const auto placement = DockPlacement(target);
        if (!placement.has_value()) {
            return InvalidGeometry<std::vector<DockTargetGeometry>>(
                "Dock target placement is invalid");
        }
        float centerX = scope.x + scope.width * 0.5F;
        float centerY = scope.y + scope.height * 0.5F;
        if (const auto* edge = std::get_if<SceneDockEdgeTarget>(&target)) {
            if (!IsDockScope(edge->scope)) {
                return InvalidGeometry<std::vector<DockTargetGeometry>>(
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
            return Result<std::vector<DockTargetGeometry>>::Ok({});
        }
        if (std::ranges::any_of(targets, [&](const auto& existing) {
                return Overlaps(existing.hitRect, hitRect);
            })) {
            return Result<std::vector<DockTargetGeometry>>::Ok({});
        }
        targets.push_back(
            {.target = target, .visibleRect = visibleRect, .hitRect = hitRect, .enabled = true});
    }
    return Result<std::vector<DockTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveBottomStripCoverageTargets(const Geometry& geometry,
                                       std::span<const BottomStripCoverage> publishedCoverages)
    -> Result<std::vector<BottomStripCoverageTargetGeometry>> {
    std::vector<BottomStripCoverageTargetGeometry> targets;
    if (publishedCoverages.empty() || !geometry.scopes.bottomStripSpanGrip.has_value()) {
        return Result<std::vector<BottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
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
        return Result<std::vector<BottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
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
            return InvalidGeometry<std::vector<BottomStripCoverageTargetGeometry>>(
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
    return Result<std::vector<BottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveSplitRatio(const SplitRatioRequest& request) -> Result<float> {
    if (!IsSizeTier(request.sizeTier)) {
        return InvalidGeometry<float>("Workspace split resize size tier is invalid");
    }
    const auto* node = FindNode(request.layout, request.splitNode);
    const auto* split = node == nullptr ? nullptr : std::get_if<BinarySplit>(&node->content);
    const auto* rootGeometry = FindNodeGeometry(request.geometry.tree, request.splitNode);
    if (split == nullptr || rootGeometry == nullptr) {
        return InvalidGeometry<float>("Workspace split resize target is invalid");
    }
    const auto firstContract = std::ranges::find(request.geometry.nodeSizeContracts, split->first,
                                                 &NodeSizeContract::nodeId);
    const auto secondContract = std::ranges::find(request.geometry.nodeSizeContracts, split->second,
                                                  &NodeSizeContract::nodeId);
    if (firstContract == request.geometry.nodeSizeContracts.end() ||
        secondContract == request.geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<float>("Workspace split resize lacks child size contracts");
    }
    const bool horizontal = split->axis == SplitAxis::LeftRight;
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

auto ResolveShellExtent(const ShellResizeRequest& request) -> Result<float> {
    const ShellExtentRange* range = nullptr;
    float raw = 0.0F;
    if (request.splitter == ShellSplitter::LeftSide) {
        if (request.geometry.shellExtentRanges.leftSideWidth.has_value()) {
            range = &*request.geometry.shellExtentRanges.leftSideWidth;
        }
        raw = request.pointer.x - request.geometry.scopes.workspace.x;
    } else if (request.splitter == ShellSplitter::RightSide) {
        if (request.geometry.shellExtentRanges.rightSideWidth.has_value()) {
            range = &*request.geometry.shellExtentRanges.rightSideWidth;
        }
        raw = RectRight(request.geometry.scopes.workspace) - request.pointer.x;
    } else if (request.splitter == ShellSplitter::BottomStrip) {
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

auto ResolveSideWidth(const SceneWorkspaceAnchors& anchors, const Geometry& geometry,
                      SceneDockEdge edge) -> Result<float> {
    return ResolveSideWidth(anchors, edge, geometry.uiScale.Value());
}

auto ResolveSidePreferredWidth(const SceneWorkspaceAnchors& anchors, const Geometry& geometry,
                               SceneDockEdge edge, const SizeContract& columnContract)
    -> Result<float> {
    DUCT_TRY_ASSIGN(const float rememberedWidth, ResolveSideWidth(anchors, geometry, edge));
    const float columnMinimum = MinimumExtent(columnContract, geometry.sizeTier).width;
    if (!std::isfinite(columnMinimum) || columnMinimum <= 0.0F) {
        return InvalidGeometry<float>("Workspace Side column minimum is invalid");
    }
    return Result<float>::Ok(std::max(rememberedWidth, columnMinimum));
}

namespace {

[[nodiscard]] auto PlanSplit(const Geometry& geometry, NodeId targetNode,
                             const SizeContract& movingContract, SceneDockPlacement placement)
    -> Result<SplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* targetGeometry = FindNodeGeometry(geometry.tree, targetNode);
    const auto targetContract =
        std::ranges::find(geometry.nodeSizeContracts, targetNode, &NodeSizeContract::nodeId);
    if (targetGeometry == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<SplitCandidate>("Workspace split target is unsolved");
    }
    const bool horizontal = axis == SplitAxis::LeftRight;
    const float available =
        (horizontal ? targetGeometry->rect.width : targetGeometry->rect.height) -
        geometry.splitterThickness;
    const auto& targetMinimum = MinimumExtent(targetContract->contract, geometry.sizeTier);
    const auto& movingMinimum = MinimumExtent(movingContract, geometry.sizeTier);
    const float targetAxis = horizontal ? targetMinimum.width : targetMinimum.height;
    const float movingAxis = horizontal ? movingMinimum.width : movingMinimum.height;
    if (!std::isfinite(available) || available < targetAxis + movingAxis) {
        return Result<SplitCandidate>::Ok(CandidateUnavailable{});
    }
    const bool incomingFirst = IsBefore(placement);
    const float firstMinimum = incomingFirst ? movingAxis : targetAxis;
    const float secondMinimum = incomingFirst ? targetAxis : movingAxis;
    const float firstLength = std::clamp(available * 0.5F, firstMinimum, available - secondMinimum);
    return Result<SplitCandidate>::Ok(SplitPlan{
        .targetNode = targetNode,
        .axis = axis,
        .firstChildRatio = firstLength / available,
    });
}

} // namespace

auto ResolveEdgeSplit(const EdgeSplitRequest& request) -> Result<SplitCandidate> {
    const SceneDockTarget target{request.target};
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return InvalidGeometry<SplitCandidate>("Edge split placement is invalid");
    }
    NodeId targetNode;
    if (!IsDockScope(request.target.scope)) {
        return InvalidGeometry<SplitCandidate>("Edge split scope is invalid");
    }
    if (request.target.scope == SceneDockScope::Local) {
        targetNode = request.anchors.viewportLeaf;
    } else if (const auto* outerRoot = DockOuterRoot(request.anchors, request.target.edge);
               outerRoot != nullptr && outerRoot->has_value()) {
        targetNode = **outerRoot;
    } else {
        return InvalidGeometry<SplitCandidate>("Outer edge split requires an existing container");
    }
    // Side capacity belongs to the complete Candidate because its shell and Main tree may reflow.
    if (request.target.edge == SceneDockEdge::Left || request.target.edge == SceneDockEdge::Right) {
        return Result<SplitCandidate>::Ok(SplitPlan{
            .targetNode = targetNode,
            .axis = SplitAxis::LeftRight,
            .firstChildRatio = kInitialSideSplitRatio,
        });
    }
    SizeContract movingContract;
    if (request.moveEntireGroup) {
        const auto found = std::ranges::find(request.geometry.nodeSizeContracts,
                                             request.sourceGroup, &NodeSizeContract::nodeId);
        if (found == request.geometry.nodeSizeContracts.end()) {
            return InvalidGeometry<SplitCandidate>("Edge split source group is unsolved");
        }
        movingContract = found->contract;
    } else {
        DUCT_TRY_ASSIGN(auto movingDescriptor, request.paneRegistry.Find(request.movingPane));
        movingContract =
            ScaleContract(movingDescriptor.get().sizeContract, request.geometry.uiScale.Value());
    }
    return PlanSplit(request.geometry, targetNode, movingContract, *placement);
}

auto ResolveDetachedSplit(const Geometry& geometry, const FrozenPaneRegistry& paneRegistry,
                          const PaneStableKey& movingPane, NodeId targetGroup,
                          SceneDockPlacement placement) -> Result<SplitPlan> {
    DUCT_TRY_ASSIGN(auto movingDescriptor, paneRegistry.Find(movingPane));
    const auto movingContract =
        ScaleContract(movingDescriptor.get().sizeContract, geometry.uiScale.Value());
    DUCT_TRY_ASSIGN(auto candidate, PlanSplit(geometry, targetGroup, movingContract, placement));
    if (std::holds_alternative<CandidateUnavailable>(candidate)) {
        return InvalidGeometry<SplitPlan>("Workspace split cannot satisfy Pane minimums");
    }
    return Result<SplitPlan>::Ok(std::move(std::get<SplitPlan>(candidate)));
}

auto ResolveEqualPaneSplit(const Layout& layout, const Geometry& geometry,
                           const FrozenPaneRegistry& paneRegistry, const PaneStableKey& movingPane,
                           NodeId targetGroup, SceneDockPlacement placement,
                           bool moveEntireSourceGroup) -> Result<EqualPaneSplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* target = FindNodeGeometry(geometry.tree, targetGroup);
    const auto targetContract =
        std::ranges::find(geometry.nodeSizeContracts, targetGroup, &NodeSizeContract::nodeId);
    if (target == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<EqualPaneSplitCandidate>(
            "Equal Pane split target is absent from solved geometry");
    }

    DUCT_TRY_ASSIGN(auto movingDescriptor, paneRegistry.Find(movingPane));
    const auto* sourceGroup = FindGroupContainingPane(layout, movingPane);
    if (sourceGroup == nullptr) {
        return InvalidGeometry<EqualPaneSplitCandidate>(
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
        return Result<EqualPaneSplitCandidate>::Ok(CandidateUnavailable{});
    }

    const float equalAvailable = 2.0F * std::max(movingMinimum, targetMinimum);
    EqualPaneSplit plan{
        .axis = axis,
        .leafPlacement = IsBefore(placement) ? SplitPlacement::Before : SplitPlacement::After,
        .leafTarget = targetGroup,
        .firstChildRatio = 0.5F,
        .requiredAxisLength = equalAvailable + geometry.splitterThickness,
    };
    if (available >= equalAvailable) {
        return Result<EqualPaneSplitCandidate>::Ok(plan);
    }

    auto current = targetGroup;
    while (const auto parentId = ParentSplit(layout, current)) {
        const auto* parentNode = FindNode(layout, *parentId);
        const auto* parent =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return InvalidGeometry<EqualPaneSplitCandidate>(
                "Equal Pane split found an invalid ancestor");
        }
        if (parent->axis == axis) {
            plan.requiresAlignedAncestorReflow = true;
            return Result<EqualPaneSplitCandidate>::Ok(plan);
        }
        current = *parentId;
    }
    if (axis == SplitAxis::LeftRight) {
        plan.requiresAlignedAncestorReflow = true;
        return Result<EqualPaneSplitCandidate>::Ok(plan);
    }
    return Result<EqualPaneSplitCandidate>::Ok(CandidateUnavailable{});
}

auto ResolveDockPreviewGeometry(const Layout& candidate, const Geometry& candidateGeometry,
                                NodeId incomingGroup) -> Result<DockPreviewGeometry> {
    const auto* incoming = FindNodeGeometry(candidateGeometry.tree, incomingGroup);
    if (incoming == nullptr || !RectIsValid(incoming->rect)) {
        return InvalidGeometry<DockPreviewGeometry>(
            "Dock preview incoming group is absent from geometry");
    }
    DockPreviewGeometry preview{.affectedRect = incoming->rect, .incomingRect = incoming->rect};
    auto runRoot = incomingGroup;
    std::optional<SplitAxis> runAxis;
    while (const auto parentId = ParentSplit(candidate, runRoot)) {
        const auto* parentNode = FindNode(candidate, *parentId);
        const auto* parent =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return InvalidGeometry<DockPreviewGeometry>(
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
        return Result<DockPreviewGeometry>::Ok(std::move(preview));
    }

    const auto* affectedGeometry = FindNodeGeometry(candidateGeometry.tree, runRoot);
    if (affectedGeometry == nullptr || !RectIsValid(affectedGeometry->rect)) {
        return InvalidGeometry<DockPreviewGeometry>(
            "Dock preview aligned run is absent from solved geometry");
    }
    preview.affectedRect = affectedGeometry->rect;
    preview.splitterAxis = runAxis;

    std::vector<NodeId> tiles;
    DUCT_TRY(CollectSameAxisTiles(candidate, runRoot, *runAxis, tiles));
    for (const auto tile : tiles) {
        if (tile == incomingGroup) {
            continue;
        }
        const auto* tileGeometry = FindNodeGeometry(candidateGeometry.tree, tile);
        if (tileGeometry == nullptr || !RectIsValid(tileGeometry->rect)) {
            return InvalidGeometry<DockPreviewGeometry>(
                "Dock preview aligned run has an unsolved neighbor");
        }
        preview.neighborRects.push_back(tileGeometry->rect);
    }

    std::vector<NodeId> splits;
    DUCT_TRY(CollectSameAxisSplits(candidate, runRoot, *runAxis, splits));
    for (const auto splitId : splits) {
        const auto splitter = std::ranges::find(candidateGeometry.tree.splitters, splitId,
                                                &SplitterGeometry::splitNodeId);
        if (splitter == candidateGeometry.tree.splitters.end() || !RectIsValid(splitter->rect)) {
            return InvalidGeometry<DockPreviewGeometry>(
                "Dock preview aligned run has an unsolved splitter");
        }
        preview.splitterRects.push_back(splitter->rect);
    }
    return Result<DockPreviewGeometry>::Ok(std::move(preview));
}

} // namespace duct::editor::workspace
