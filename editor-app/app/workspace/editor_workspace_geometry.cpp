#include "editor_workspace_geometry.h"

#include "editor_pane_registry.h"
#include "editor_workspace_layout_ops.h"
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

[[nodiscard]] auto ResolveSideWidth(const SceneWorkspaceAnchors& anchors, SceneDockEdge edge,
                                    float scale) -> Result<float> {
    if (!std::isfinite(scale) || scale <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace Side width requires a valid UI scale",
                                  ErrorSubsystem::Editor);
    }
    float rememberedWidth = 0.0F;
    if (edge == SceneDockEdge::Left) {
        rememberedWidth = anchors.leftSideRememberedWidth;
    } else if (edge == SceneDockEdge::Right) {
        rememberedWidth = anchors.rightSideRememberedWidth;
    } else {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace Side width requires a horizontal edge",
                                  ErrorSubsystem::Editor);
    }
    if (!std::isfinite(rememberedWidth) || rememberedWidth <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace Side remembered width is invalid",
                                  ErrorSubsystem::Editor);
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
        return Result<SizeContract>::Err(ErrorCode::InvalidData,
                                         "Workspace geometry references an unknown node",
                                         ErrorSubsystem::Editor);
    }
    const auto index = static_cast<std::size_t>(id.Value() - 1U);
    if (contracts[index].has_value()) {
        return Result<SizeContract>::Ok(*contracts[index]);
    }
    if (resolving[index]) {
        return Result<SizeContract>::Err(ErrorCode::InvalidData,
                                         "Workspace geometry found a cyclic node tree",
                                         ErrorSubsystem::Editor);
    }
    resolving[index] = true;
    const auto* node = FindNode(layout, id);
    if (node == nullptr) {
        return Result<SizeContract>::Err(ErrorCode::InvalidData,
                                         "Workspace geometry references an unknown node",
                                         ErrorSubsystem::Editor);
    }

    SizeContract resolved;
    if (std::holds_alternative<ViewportLeaf>(node->content)) {
        resolved = ScaleContract(viewportContract, uiScale);
    } else if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
        if (group->tabs.empty()) {
            return Result<SizeContract>::Err(ErrorCode::InvalidData,
                                             "Workspace geometry cannot solve an empty Pane group",
                                             ErrorSubsystem::Editor);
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
            return Result<SizeContract>::Err(ErrorCode::InvalidData,
                                             "Workspace geometry found an invalid split axis",
                                             ErrorSubsystem::Editor);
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
        return Result<SizeContract>::Err(
            ErrorCode::InvalidData, "Workspace geometry produced an invalid node size contract",
            ErrorSubsystem::Editor);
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
        return Result<LogicalExtent>::Err(ErrorCode::InvalidData,
                                          "Workspace ratio minimum references an unknown node",
                                          ErrorSubsystem::Editor);
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr) {
        if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
            !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
            return Result<LogicalExtent>::Err(
                ErrorCode::InvalidData, "Workspace ratio minimum is missing a node size contract",
                ErrorSubsystem::Editor);
        }
        return Result<LogicalExtent>::Ok(
            MinimumExtent(*contracts[static_cast<std::size_t>(id.Value() - 1U)], tier));
    }
    if (!IsSplitAxis(split->axis) || !std::isfinite(split->ratio) || split->ratio <= 0.0F ||
        split->ratio >= 1.0F) {
        return Result<LogicalExtent>::Err(ErrorCode::InvalidData,
                                          "Workspace ratio minimum requires a valid split",
                                          ErrorSubsystem::Editor);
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
        return Result<LogicalExtent>::Err(ErrorCode::InvalidData,
                                          "Workspace ratio minimum produced an invalid extent",
                                          ErrorSubsystem::Editor);
    }
    return Result<LogicalExtent>::Ok(minimum);
}

[[nodiscard]] auto ContractAt(std::span<const std::optional<SizeContract>> contracts, NodeId id)
    -> Result<std::reference_wrapper<const SizeContract>> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > contracts.size() ||
        !contracts[static_cast<std::size_t>(id.Value() - 1U)].has_value()) {
        return Result<std::reference_wrapper<const SizeContract>>::Err(
            ErrorCode::InvalidData, "Workspace geometry is missing a node size contract",
            ErrorSubsystem::Editor);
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
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Workspace tree solve received invalid geometry",
                                 ErrorSubsystem::Editor);
    }
    const auto index = static_cast<std::size_t>(id.Value() - 1U);
    if (visited[index]) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Workspace tree geometry contains a shared node",
                                 ErrorSubsystem::Editor);
    }
    visited[index] = true;
    geometry.nodes.push_back({.nodeId = id, .rect = rect});
    const auto* node = FindNode(layout, id);
    const auto* split = node == nullptr ? nullptr : std::get_if<BinarySplit>(&node->content);
    if (split == nullptr) {
        return node == nullptr ? Result<bool>::Err(ErrorCode::InvalidData,
                                                   "Workspace tree references an unknown node",
                                                   ErrorSubsystem::Editor)
                               : Result<bool>::Ok(true);
    }
    if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Workspace tree split ratio is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!IsSplitAxis(split->axis)) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Workspace tree split axis is invalid",
                                 ErrorSubsystem::Editor);
    }

    const auto axis = collapsedContainer ? SplitAxis::LeftRight : split->axis;
    const float laidSplitter = collapsedContainer ? 0.0F : splitterThickness;
    const float available = AxisLength(rect, axis) - laidSplitter;
    if (available <= 0.0F) {
        return Result<bool>::Ok(false);
    }
    float firstLength = available * split->ratio;
    if (!collapsedContainer) {
        DUCT_TRY_ASSIGN(auto firstContract, ContractAt(contracts, split->first));
        DUCT_TRY_ASSIGN(auto secondContract, ContractAt(contracts, split->second));
        const float firstAxis = AxisMinimum(firstContract.get(), axis, tier);
        const float secondAxis = AxisMinimum(secondContract.get(), axis, tier);
        const float cross = AxisCrossLength(rect, axis);
        const float crossMinimum = std::max(AxisCrossMinimum(firstContract.get(), axis, tier),
                                            AxisCrossMinimum(secondContract.get(), axis, tier));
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

[[nodiscard]] constexpr auto CoverageIncludesLeft(BottomStripCoverage coverage) noexcept -> bool {
    return coverage == BottomStripCoverage::LeftAndMain || coverage == BottomStripCoverage::Full;
}

[[nodiscard]] constexpr auto CoverageIncludesRight(BottomStripCoverage coverage) noexcept -> bool {
    return coverage == BottomStripCoverage::MainAndRight || coverage == BottomStripCoverage::Full;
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
        toolVisible ? AxisMinimum(toolContract, SplitAxis::LeftRight, request.sizeTier) : 0.0F;

    const bool hasLeft = request.anchors.leftSideRoot.has_value();
    const bool hasRight = request.anchors.rightSideRoot.has_value();
    float leftMinimum = 0.0F;
    float rightMinimum = 0.0F;
    if (hasLeft) {
        DUCT_TRY_ASSIGN(auto contract, ContractAt(contracts, *request.anchors.leftSideRoot));
        leftMinimum = AxisMinimum(contract.get(), SplitAxis::LeftRight, request.sizeTier);
    }
    if (hasRight) {
        DUCT_TRY_ASSIGN(auto contract, ContractAt(contracts, *request.anchors.rightSideRoot));
        rightMinimum = AxisMinimum(contract.get(), SplitAxis::LeftRight, request.sizeTier);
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
        if (maximumToolWidth < toolMinimum) {
            return Result<ShellCandidate>::Ok(CandidateUnavailable{});
        }
        const float toolWidth = std::clamp(toolContract.ideal.width, toolMinimum, maximumToolWidth);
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
            maximum = std::min(
                maximum, request.workspaceRect.height - request.splitterThickness -
                             AxisMinimum(toolContract, SplitAxis::TopBottom, request.sizeTier));
        }
        if (includeLeft && request.anchors.leftSideRoot.has_value()) {
            DUCT_TRY_ASSIGN(auto leftContract,
                            ContractAt(contracts, *request.anchors.leftSideRoot));
            maximum = std::min(maximum, request.workspaceRect.height - request.splitterThickness -
                                            AxisMinimum(leftContract.get(), SplitAxis::TopBottom,
                                                        request.sizeTier));
        }
        if (includeRight && request.anchors.rightSideRoot.has_value()) {
            DUCT_TRY_ASSIGN(auto rightContract,
                            ContractAt(contracts, *request.anchors.rightSideRoot));
            maximum = std::min(maximum, request.workspaceRect.height - request.splitterThickness -
                                            AxisMinimum(rightContract.get(), SplitAxis::TopBottom,
                                                        request.sizeTier));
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

struct CenteredTargetRects {
    LogicalRect visibleRect;
    LogicalRect hitRect;
};

[[nodiscard]] auto MakeCenteredTargetRects(float x, float y, float visibleSize,
                                           float hitSize) noexcept -> CenteredTargetRects {
    return {.visibleRect = CenteredRect(x, y, visibleSize), .hitRect = CenteredRect(x, y, hitSize)};
}

[[nodiscard]] auto TargetScope(const Geometry& geometry, const SceneDockTarget& target)
    -> Result<LogicalRect> {
    if (const auto* pane = std::get_if<SceneDockPaneTarget>(&target)) {
        const auto* node = FindNodeGeometry(geometry, pane->paneGroup);
        return node == nullptr
                   ? Result<LogicalRect>::Err(ErrorCode::InvalidData,
                                              "Dock target Pane is absent from geometry",
                                              ErrorSubsystem::Editor)
                   : Result<LogicalRect>::Ok(node->rect);
    }
    if (std::holds_alternative<SceneDockEdgeTarget>(target)) {
        return Result<LogicalRect>::Ok(geometry.scopes.viewportDockHost);
    }
    return Result<LogicalRect>::Err(ErrorCode::InvalidData, "Dock target type is unknown",
                                    ErrorSubsystem::Editor);
}

[[nodiscard]] auto AxisForPlacement(SceneDockPlacement placement) -> Result<SplitAxis> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right) {
        return Result<SplitAxis>::Ok(SplitAxis::LeftRight);
    }
    if (placement == SceneDockPlacement::Top || placement == SceneDockPlacement::Bottom) {
        return Result<SplitAxis>::Ok(SplitAxis::TopBottom);
    }
    return Result<SplitAxis>::Err(ErrorCode::InvalidData, "Tab placement does not create a split",
                                  ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto IsBefore(SceneDockPlacement placement) noexcept -> bool {
    return placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top;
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

[[nodiscard]] auto CollectAlignedRun(const Layout& layout, NodeId nodeId, SplitAxis axis,
                                     std::vector<NodeId>& tiles, std::vector<NodeId>& splits)
    -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Dock preview aligned run references an unknown node",
                                 ErrorSubsystem::Editor);
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr || split->axis != axis) {
        tiles.push_back(nodeId);
        return Result<void>::Ok();
    }
    splits.push_back(nodeId);
    DUCT_TRY(CollectAlignedRun(layout, split->first, axis, tiles, splits));
    return CollectAlignedRun(layout, split->second, axis, tiles, splits);
}

} // namespace

auto FindNodeGeometry(const Geometry& geometry, NodeId nodeId) -> const NodeGeometry* {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId, &NodeGeometry::nodeId);
    return found == geometry.tree.nodes.end() ? nullptr : &*found;
}

auto SolveTreeGeometry(const Layout& layout, NodeId root, LogicalRect rootRect,
                       float splitterThickness) -> Result<TreeGeometry> {
    if (!RectIsValid(rootRect) || !std::isfinite(splitterThickness) || splitterThickness < 0.0F) {
        return Result<TreeGeometry>::Err(
            ErrorCode::InvalidData,
            "Workspace tree geometry requires a positive rectangle and splitter thickness",
            ErrorSubsystem::Editor);
    }
    std::vector<std::optional<SizeContract>> unconstrained(
        layout.nodes.Nodes().size(),
        SizeContract{.ideal = {.width = 1.0F, .height = 1.0F},
                     .usableMinimum = {.width = 1.0F, .height = 1.0F},
                     .emergencyMinimum = {.width = 1.0F, .height = 1.0F}});
    DUCT_TRY_ASSIGN(auto candidate, SolveTree(layout, root, rootRect, splitterThickness,
                                              SizeTier::EmergencyMinimum, unconstrained));
    if (std::holds_alternative<CandidateUnavailable>(candidate)) {
        return Result<TreeGeometry>::Err(
            ErrorCode::InvalidData,
            "Workspace tree geometry cannot satisfy its active size constraints",
            ErrorSubsystem::Editor);
    }
    return Result<TreeGeometry>::Ok(std::move(std::get<TreeGeometry>(candidate)));
}

auto SolveCandidateGeometry(const GeometryRequest& request) -> Result<GeometryCandidate> {
    if (!RectIsValid(request.workspaceRect) || !std::isfinite(request.splitterThickness) ||
        request.splitterThickness < 0.0F || !std::isfinite(request.paneTabHeight) ||
        request.paneTabHeight <= 0.0F || !IsValidSizeContract(request.viewportSizeContract) ||
        !IsSizeTier(request.sizeTier)) {
        return Result<GeometryCandidate>::Err(ErrorCode::InvalidData,
                                              "Workspace geometry request is invalid",
                                              ErrorSubsystem::Editor);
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
    const auto* viewport = FindNodeGeometry(geometry, request.anchors.viewportLeaf);
    if (viewport == nullptr) {
        return Result<GeometryCandidate>::Err(ErrorCode::InvalidData,
                                              "Workspace geometry did not solve the viewport leaf",
                                              ErrorSubsystem::Editor);
    }
    geometry.scopes.viewport = viewport->rect;
    geometry.scopes.viewportDockHost = viewport->rect;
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
        return Result<Geometry>::Err(
            ErrorCode::InvalidData, "Workspace geometry cannot satisfy its active size constraints",
            ErrorSubsystem::Editor);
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
            return Result<std::vector<DockTargetGeometry>>::Err(
                ErrorCode::InvalidData, "Dock targets must share one literal leaf scope",
                ErrorSubsystem::Editor);
        }
        const auto placement = DockPlacement(target);
        if (!placement.has_value()) {
            return Result<std::vector<DockTargetGeometry>>::Err(
                ErrorCode::InvalidData, "Dock target placement is invalid", ErrorSubsystem::Editor);
        }
        float centerX = scope.x + scope.width * 0.5F;
        float centerY = scope.y + scope.height * 0.5F;
        if (const auto* edge = std::get_if<SceneDockEdgeTarget>(&target)) {
            if (!IsDockScope(edge->scope)) {
                return Result<std::vector<DockTargetGeometry>>::Err(
                    ErrorCode::InvalidData, "Dock target scope is invalid", ErrorSubsystem::Editor);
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
        const auto targetRects = MakeCenteredTargetRects(centerX, centerY, visibleSize, hitSize);
        if (!Contains(scope, targetRects.hitRect)) {
            return Result<std::vector<DockTargetGeometry>>::Ok({});
        }
        if (std::ranges::any_of(targets, [&](const auto& existing) {
                return Overlaps(existing.hitRect, targetRects.hitRect);
            })) {
            return Result<std::vector<DockTargetGeometry>>::Ok({});
        }
        targets.push_back({.target = target,
                           .visibleRect = targetRects.visibleRect,
                           .hitRect = targetRects.hitRect,
                           .enabled = true});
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
            return Result<std::vector<BottomStripCoverageTargetGeometry>>::Err(
                ErrorCode::InvalidData, "Bottom Strip coverage target is invalid",
                ErrorSubsystem::Editor);
        }
        const float centerX =
            groupCenterX + (static_cast<float>(index) -
                            static_cast<float>(publishedCoverages.size() - 1U) * 0.5F) *
                               centerDistance;
        const auto targetRects = MakeCenteredTargetRects(centerX, centerY, visibleSize, hitSize);
        targets.push_back({.coverage = coverage,
                           .visibleRect = targetRects.visibleRect,
                           .hitRect = targetRects.hitRect,
                           .enabled = true});
    }
    return Result<std::vector<BottomStripCoverageTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveSplitRatio(const SplitRatioRequest& request) -> Result<float> {
    if (!IsSizeTier(request.sizeTier)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace split resize size tier is invalid",
                                  ErrorSubsystem::Editor);
    }
    const auto* node = FindNode(request.layout, request.splitNode);
    const auto* split = node == nullptr ? nullptr : std::get_if<BinarySplit>(&node->content);
    const auto* rootGeometry = FindNodeGeometry(request.geometry, request.splitNode);
    if (split == nullptr || rootGeometry == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace split resize target is invalid",
                                  ErrorSubsystem::Editor);
    }
    const auto firstContract = std::ranges::find(request.geometry.nodeSizeContracts, split->first,
                                                 &NodeSizeContract::nodeId);
    const auto secondContract = std::ranges::find(request.geometry.nodeSizeContracts, split->second,
                                                  &NodeSizeContract::nodeId);
    if (firstContract == request.geometry.nodeSizeContracts.end() ||
        secondContract == request.geometry.nodeSizeContracts.end()) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace split resize lacks child size contracts",
                                  ErrorSubsystem::Editor);
    }
    const bool horizontal = split->axis == SplitAxis::LeftRight;
    const float available =
        AxisLength(rootGeometry->rect, split->axis) - request.geometry.splitterThickness;
    const float pointer = horizontal ? request.pointer.x - rootGeometry->rect.x
                                     : request.pointer.y - rootGeometry->rect.y;
    const float minimum = AxisMinimum(firstContract->contract, split->axis, request.sizeTier);
    const float maximum =
        available - AxisMinimum(secondContract->contract, split->axis, request.sizeTier);
    if (maximum < minimum) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace split cannot satisfy child minimums",
                                  ErrorSubsystem::Editor);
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
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace shell splitter identity is invalid",
                                  ErrorSubsystem::Editor);
    }
    if (range == nullptr || range->maximum < range->minimum) {
        return Result<float>::Err(ErrorCode::InvalidData, "Workspace shell splitter is unavailable",
                                  ErrorSubsystem::Editor);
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
    const float columnMinimum =
        AxisMinimum(columnContract, SplitAxis::LeftRight, geometry.sizeTier);
    if (!std::isfinite(columnMinimum) || columnMinimum <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Workspace Side column minimum is invalid",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(std::max(rememberedWidth, columnMinimum));
}

namespace {

[[nodiscard]] auto PlanSplit(const Geometry& geometry, NodeId targetNode,
                             const SizeContract& movingContract, SceneDockPlacement placement)
    -> Result<SplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* targetGeometry = FindNodeGeometry(geometry, targetNode);
    const auto targetContract =
        std::ranges::find(geometry.nodeSizeContracts, targetNode, &NodeSizeContract::nodeId);
    if (targetGeometry == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return Result<SplitCandidate>::Err(
            ErrorCode::InvalidData, "Workspace split target is unsolved", ErrorSubsystem::Editor);
    }
    const float available = AxisLength(targetGeometry->rect, axis) - geometry.splitterThickness;
    const float targetAxis = AxisMinimum(targetContract->contract, axis, geometry.sizeTier);
    const float movingAxis = AxisMinimum(movingContract, axis, geometry.sizeTier);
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
        return Result<SplitCandidate>::Err(
            ErrorCode::InvalidData, "Edge split placement is invalid", ErrorSubsystem::Editor);
    }
    NodeId targetNode;
    if (!IsDockScope(request.target.scope)) {
        return Result<SplitCandidate>::Err(ErrorCode::InvalidData, "Edge split scope is invalid",
                                           ErrorSubsystem::Editor);
    }
    if (request.target.scope == SceneDockScope::Local) {
        targetNode = request.anchors.viewportLeaf;
    } else if (const auto* outerRoot = DockOuterRoot(request.anchors, request.target.edge);
               outerRoot != nullptr && outerRoot->has_value()) {
        targetNode = **outerRoot;
    } else {
        return Result<SplitCandidate>::Err(ErrorCode::InvalidData,
                                           "Outer edge split requires an existing container",
                                           ErrorSubsystem::Editor);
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
            return Result<SplitCandidate>::Err(ErrorCode::InvalidData,
                                               "Edge split source group is unsolved",
                                               ErrorSubsystem::Editor);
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
        return Result<SplitPlan>::Err(ErrorCode::InvalidData,
                                      "Workspace split cannot satisfy Pane minimums",
                                      ErrorSubsystem::Editor);
    }
    return Result<SplitPlan>::Ok(std::move(std::get<SplitPlan>(candidate)));
}

auto ResolveEqualPaneSplit(const Layout& layout, const Geometry& geometry,
                           const FrozenPaneRegistry& paneRegistry, const PaneStableKey& movingPane,
                           NodeId targetGroup, SceneDockPlacement placement,
                           bool moveEntireSourceGroup) -> Result<EqualPaneSplitCandidate> {
    DUCT_TRY_ASSIGN(auto axis, AxisForPlacement(placement));
    const auto* target = FindNodeGeometry(geometry, targetGroup);
    const auto targetContract =
        std::ranges::find(geometry.nodeSizeContracts, targetGroup, &NodeSizeContract::nodeId);
    if (target == nullptr || targetContract == geometry.nodeSizeContracts.end()) {
        return Result<EqualPaneSplitCandidate>::Err(
            ErrorCode::InvalidData, "Equal Pane split target is absent from solved geometry",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto movingDescriptor, paneRegistry.Find(movingPane));
    const auto* sourceGroup = FindGroupContainingPane(layout, movingPane);
    if (sourceGroup == nullptr) {
        return Result<EqualPaneSplitCandidate>::Err(
            ErrorCode::InvalidData,
            "Equal Pane split requires the moving Pane to belong to a group",
            ErrorSubsystem::Editor);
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
    while (const auto parentId = FindParentSplit(layout, current)) {
        const auto* parentNode = FindNode(layout, *parentId);
        const auto* parent =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return Result<EqualPaneSplitCandidate>::Err(
                ErrorCode::InvalidData, "Equal Pane split found an invalid ancestor",
                ErrorSubsystem::Editor);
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
    const auto* incoming = FindNodeGeometry(candidateGeometry, incomingGroup);
    if (incoming == nullptr || !RectIsValid(incoming->rect)) {
        return Result<DockPreviewGeometry>::Err(
            ErrorCode::InvalidData, "Dock preview incoming group is absent from geometry",
            ErrorSubsystem::Editor);
    }
    DockPreviewGeometry preview{.affectedRect = incoming->rect, .incomingRect = incoming->rect};
    auto runRoot = incomingGroup;
    std::optional<SplitAxis> runAxis;
    while (const auto parentId = FindParentSplit(candidate, runRoot)) {
        const auto* parentNode = FindNode(candidate, *parentId);
        const auto* parent =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return Result<DockPreviewGeometry>::Err(ErrorCode::InvalidData,
                                                    "Dock preview found an invalid parent split",
                                                    ErrorSubsystem::Editor);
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

    const auto* affectedGeometry = FindNodeGeometry(candidateGeometry, runRoot);
    if (affectedGeometry == nullptr || !RectIsValid(affectedGeometry->rect)) {
        return Result<DockPreviewGeometry>::Err(
            ErrorCode::InvalidData, "Dock preview aligned run is absent from solved geometry",
            ErrorSubsystem::Editor);
    }
    preview.affectedRect = affectedGeometry->rect;
    preview.splitterAxis = runAxis;

    std::vector<NodeId> tiles;
    std::vector<NodeId> splits;
    DUCT_TRY(CollectAlignedRun(candidate, runRoot, *runAxis, tiles, splits));
    for (const auto tile : tiles) {
        if (tile == incomingGroup) {
            continue;
        }
        const auto* tileGeometry = FindNodeGeometry(candidateGeometry, tile);
        if (tileGeometry == nullptr || !RectIsValid(tileGeometry->rect)) {
            return Result<DockPreviewGeometry>::Err(
                ErrorCode::InvalidData, "Dock preview aligned run has an unsolved neighbor",
                ErrorSubsystem::Editor);
        }
        preview.neighborRects.push_back(tileGeometry->rect);
    }

    for (const auto splitId : splits) {
        const auto splitter = std::ranges::find(candidateGeometry.tree.splitters, splitId,
                                                &SplitterGeometry::splitNodeId);
        if (splitter == candidateGeometry.tree.splitters.end() || !RectIsValid(splitter->rect)) {
            return Result<DockPreviewGeometry>::Err(
                ErrorCode::InvalidData, "Dock preview aligned run has an unsolved splitter",
                ErrorSubsystem::Editor);
        }
        preview.splitterRects.push_back(splitter->rect);
    }
    return Result<DockPreviewGeometry>::Ok(std::move(preview));
}

} // namespace duct::editor::workspace
