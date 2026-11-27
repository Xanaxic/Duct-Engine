#include "editor_workspace_session_internal.h"

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_layout_defaults.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_candidate_solver.h"
#include "editor_workspace_layout_ops.h"
#include "editor_workspace_recovery.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor::workspace {

using session_detail::ApplyBottomStripCollapsed;
using session_detail::FinalizeCommand;
using session_detail::HasCapability;

namespace {

[[nodiscard]] auto RemapRequiredNode(const NodeRemap& remap, NodeId source, std::string_view name)
    -> Result<NodeId> {
    auto resolved = remap.Resolve(source);
    if (resolved.IsErr()) {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace transaction lost required " + std::string(name),
                                   ErrorSubsystem::Editor);
    }
    return resolved;
}

void RemapOptionalRoot(std::optional<NodeId>& root, const NodeRemap& remap) {
    if (!root.has_value()) {
        return;
    }
    auto resolved = remap.Resolve(*root);
    root = resolved.IsOk() ? std::optional{resolved.Unwrap()} : std::nullopt;
}

[[nodiscard]] auto RemapAcceptedReferences(AcceptedState& candidate, const NodeRemap& remap)
    -> Result<void> {
    DUCT_TRY_ASSIGN(candidate.anchors.viewportLeaf,
                    RemapRequiredNode(remap, candidate.anchors.viewportLeaf, "viewport anchor"));
    DUCT_TRY_ASSIGN(
        candidate.anchors.mainWorkAreaRoot,
        RemapRequiredNode(remap, candidate.anchors.mainWorkAreaRoot, "main work area anchor"));
    RemapOptionalRoot(candidate.anchors.bottomStrip.root, remap);
    RemapOptionalRoot(candidate.anchors.leftSideRoot, remap);
    RemapOptionalRoot(candidate.anchors.rightSideRoot, remap);

    for (auto& hiddenPane : candidate.hidden.panes) {
        auto* docked = std::get_if<DockedPaneRecovery>(&hiddenPane.recovery);
        if (docked == nullptr) {
            continue;
        }
        std::vector<RecoveryCandidate> retainedCandidates;
        retainedCandidates.reserve(docked->candidates.size());
        for (auto recoveryCandidate : docked->candidates) {
            bool retained = std::visit(
                [&](auto& typedCandidate) {
                    using Candidate = std::decay_t<decltype(typedCandidate)>;
                    if constexpr (std::is_same_v<Candidate, TabRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.paneGroup);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.paneGroup = remapped.Unwrap();
                        const auto* node = FindNode(candidate.layout, typedCandidate.paneGroup);
                        const auto* group =
                            node == nullptr ? nullptr : std::get_if<PaneGroup>(&node->content);
                        return group != nullptr && typedCandidate.tabIndex <= group->tabs.size();
                    } else if constexpr (std::is_same_v<Candidate, SplitRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.targetNode);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.targetNode = remapped.Unwrap();
                        return FindNode(candidate.layout, typedCandidate.targetNode) != nullptr;
                    } else {
                        return true;
                    }
                },
                recoveryCandidate);
            if (retained) {
                retainedCandidates.push_back(std::move(recoveryCandidate));
            }
        }
        docked->candidates = std::move(retainedCandidates);
    }

    for (auto& group : candidate.hidden.floatingGroups) {
        auto* visible = std::get_if<VisibleFloatingRecoveryPlacement>(&group.placement);
        if (visible == nullptr) {
            continue;
        }
        DUCT_TRY_ASSIGN(visible->root,
                        RemapRequiredNode(remap, visible->root, "visible floating recovery root"));
    }
    return Result<void>::Ok();
}

} // namespace

namespace session_detail {

[[nodiscard]] auto FinalizeCommand(AcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
                                   std::span<const NodeId> discardedEmptyPaneTrees)
    -> Result<void> {
    const auto roots = SceneWorkspaceProductRoots(candidate.anchors);
    DUCT_TRY_ASSIGN(auto remap, NormalizeLayout(candidate.layout, roots, discardedEmptyPaneTrees));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    return ValidateAcceptedState(candidate, paneRegistry);
}

[[nodiscard]] auto HasCapability(PaneCapabilities capabilities, PaneCapabilities required) noexcept
    -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

} // namespace session_detail

namespace {

[[nodiscard]] auto ValidateCommandGeometry(const AcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const Geometry& geometry, SizeTier sizeTier)
    -> Result<void>;

} // namespace

namespace session_detail {

[[nodiscard]] auto ApplyBottomStripCollapsed(AcceptedState candidate,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const Geometry& geometry, bool collapsed,
                                             const std::optional<PaneStableKey>& activatePane,
                                             SizeTier sizeTier) -> Result<AcceptedState> {
    if (!candidate.anchors.bottomStrip.root.has_value()) {
        return Result<AcceptedState>::Err(ErrorCode::InvalidState,
                                          "Bottom Strip collapse requires a visible Bottom Strip",
                                          ErrorSubsystem::Editor);
    }
    auto& strip = candidate.anchors.bottomStrip;
    const float scale = geometry.uiScale.Value();
    if (collapsed && !strip.collapsed) {
        if (!geometry.scopes.bottomStrip.has_value()) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip collapse requires solved Bottom Strip geometry",
                ErrorSubsystem::Editor);
        }
        const float remembered = geometry.scopes.bottomStrip->height / scale;
        if (!std::isfinite(remembered) || remembered <= 0.0F) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip collapse requires a positive remembered height",
                ErrorSubsystem::Editor);
        }
        strip.rememberedHeight = remembered;
        strip.collapsed = true;
    } else if (!collapsed && strip.collapsed) {
        if (!std::isfinite(strip.rememberedHeight) || strip.rememberedHeight <= 0.0F) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip expand requires a positive remembered height",
                ErrorSubsystem::Editor);
        }
        strip.collapsed = false;
    }

    if (activatePane.has_value()) {
        DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(candidate.layout, *activatePane));
        DUCT_TRY_ASSIGN(const auto inStrip,
                        SubtreeContainsNode(candidate.layout, *strip.root, location.paneGroup));
        if (!inStrip) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip expand can only activate a Pane in the Bottom Strip",
                ErrorSubsystem::Editor);
        }
        DUCT_TRY(ActivatePaneTab(candidate.layout, location.paneGroup, *activatePane));
    }

    DUCT_TRY(FinalizeCommand(candidate, paneRegistry));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<AcceptedState>::Ok(std::move(candidate));
}

} // namespace session_detail

namespace {

[[nodiscard]] auto ValidateCommandGeometry(const AcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const Geometry& geometry, SizeTier sizeTier)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveGeometry({
                        .layout = candidate.layout,
                        .paneRegistry = paneRegistry,
                        .anchors = candidate.anchors,
                        .toolStation = candidate.toolStation,
                        .workspaceRect = geometry.scopes.workspace,
                        .viewportSizeContract = geometry.viewportSizeContract,
                        .splitterThickness = geometry.splitterThickness,
                        .uiScale = geometry.uiScale,
                        .sizeTier = sizeTier,
                        .paneTabHeight = geometry.paneTabHeight,
                    }));
    (void)candidateGeometry;
    return Result<void>::Ok();
}

} // namespace

Session::Session(workspace::AcceptedState accepted, const FrozenPaneRegistry& paneRegistry)
    : paneRegistry_(&paneRegistry), accepted_(std::move(accepted)) {}

auto Session::Create(workspace::AcceptedState accepted, const FrozenPaneRegistry& paneRegistry)
    -> Result<Session> {
    DUCT_TRY(ValidateAcceptedState(accepted, paneRegistry));
    Session session(std::move(accepted), paneRegistry);
    for (auto& floatingRoot : session.accepted_.layout.floatingRoots) {
        if (floatingRoot.windowId.IsValid()) {
            if (floatingRoot.windowId.Value() == std::numeric_limits<std::uint64_t>::max()) {
                return Result<Session>::Err(
                    ErrorCode::InvalidState,
                    "Workspace floating Window identity exhausted the process-local range",
                    ErrorSubsystem::Editor);
            }
            session.nextFloatingWindowId_ =
                std::max(session.nextFloatingWindowId_, floatingRoot.windowId.Value() + 1U);
            continue;
        }
        DUCT_TRY_ASSIGN(floatingRoot.windowId, session.AllocateFloatingWindowId());
    }
    // Floating Window identity allocation changed the accepted state; validate again after
    // allocation.
    DUCT_TRY(ValidateAcceptedState(session.accepted_, paneRegistry));
    return Result<Session>::Ok(std::move(session));
}

auto Session::AllocateFloatingWindowId() -> Result<FloatingWindowId> {
    if (nextFloatingWindowId_ == 0 ||
        nextFloatingWindowId_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<FloatingWindowId>::Err(
            ErrorCode::InvalidState, "Workspace floating Window identity range is exhausted",
            ErrorSubsystem::Editor);
    }
    return Result<FloatingWindowId>::Ok(FloatingWindowId{nextFloatingWindowId_++});
}

auto Session::Apply(const Intent& intent) -> Result<void> {
    return Apply(intent, ApplyIntentDesc{});
}

auto Session::Apply(const Intent& intent, const ApplyIntentDesc& desc) -> Result<void> {
    return std::visit(
        [&](const auto& typed) -> Result<void> {
            using T = std::decay_t<decltype(typed)>;
            if constexpr (std::is_same_v<T, ActivatePaneTabIntent>) {
                return ActivatePaneTab(typed);
            } else if constexpr (std::is_same_v<T, ClosePaneIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane close requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                return ClosePane(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, ShowPaneIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane show requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                if (desc.paneKeys == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane show requires pane keys",
                                             ErrorSubsystem::Editor);
                }
                return ShowPane(typed, *desc.geometry, *desc.paneKeys);
            } else if constexpr (std::is_same_v<T, ResetLayoutIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                if (desc.paneKeys == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires pane keys",
                                             ErrorSubsystem::Editor);
                }
                if (desc.metrics == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires layout metrics",
                                             ErrorSubsystem::Editor);
                }
                return ResetWorkspace(typed, *desc.geometry, *desc.paneKeys, *desc.metrics);
            } else if constexpr (std::is_same_v<T, PressResizeIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace resize press requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                return PressResize(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, MoveResizeIntent>) {
                return MoveResize(typed);
            } else if constexpr (std::is_same_v<T, ReleaseResizeIntent>) {
                ReleaseResize(typed);
                return Result<void>::Ok();
            } else if constexpr (std::is_same_v<T, PressPaneTabIntent>) {
                return PressPaneTab(typed);
            } else if constexpr (std::is_same_v<T, MovePaneTabIntent>) {
                return MovePaneTab(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleasePaneTabIntent>) {
                return ReleasePaneTab(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, PressBottomStripSpanGripIntent>) {
                return PressBottomStripSpanGrip(typed);
            } else if constexpr (std::is_same_v<T, MoveBottomStripSpanGripIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Bottom Strip span move requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return MoveBottomStripSpanGrip(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleaseBottomStripSpanGripIntent>) {
                return ReleaseBottomStripSpanGrip(typed);
            } else if constexpr (std::is_same_v<T, PressPaneGroupDragIntent>) {
                return PressPaneGroupDrag(typed);
            } else if constexpr (std::is_same_v<T, MovePaneGroupDragIntent>) {
                return MovePaneGroupDrag(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleasePaneGroupDragIntent>) {
                return ReleasePaneGroupDrag(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, CloseFloatingWindowIntent>) {
                return CloseFloatingWindow(typed);
            } else if constexpr (std::is_same_v<T, SetContextDeckExpandedIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Context Deck expansion requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return SetContextDeckExpanded(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, SetBottomStripCollapsedIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Bottom Strip collapse requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return SetBottomStripCollapsed(typed, *desc.geometry);
            } else {
                static_assert(kUnhandledIntent<T>, "unhandled workspace::Intent alternative");
            }
        },
        intent);
}

auto Session::Apply(std::span<const Intent> intents) -> Result<void> {
    return Apply(intents, ApplyIntentDesc{});
}

auto Session::Apply(std::span<const Intent> intents, const ApplyIntentDesc& desc) -> Result<void> {
    for (const auto& intent : intents) {
        DUCT_TRY(Apply(intent, desc));
    }
    return Result<void>::Ok();
}

auto Session::ActivatePaneTab(const ActivatePaneTabIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane activation is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane activation requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    workspace::AcceptedState candidate = accepted_;
    DUCT_TRY(workspace::ActivatePaneTab(candidate.layout, intent.paneGroup, intent.pane));
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto Session::ClosePane(const ClosePaneIntent& intent, const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane close is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane close requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    if (!HasCapability(descriptor.get().capabilities, PaneCapabilities::Close)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane does not have close capability",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto candidate, PrepareCloseCandidate(accepted_, intent.pane));
    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::ShowPane(const ShowPaneIntent& intent, const Geometry& geometry,
                       const SceneWorkspacePaneKeys& paneKeys) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane show is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane show requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto prepared, PrepareShowPane(accepted_, intent.pane, *paneRegistry_, geometry,
                                                   intent.sizeTier, paneKeys));
    if (!prepared.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane has no available recovery path",
                                 ErrorSubsystem::Editor);
    }
    auto show = std::move(*prepared);
    if (show.newWindowRect.has_value()) {
        DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
        show.candidate.layout.floatingRoots.push_back({
            .windowId = windowId,
            .root = *show.projectedRoot,
            .logicalRect = *show.newWindowRect,
        });
    }
    return AcceptValidatedCandidate(std::move(show.candidate), geometry, intent.sizeTier,
                                    show.discardedRoot);
}

auto Session::ResetWorkspace(const ResetLayoutIntent& intent, const Geometry& geometry,
                             const SceneWorkspacePaneKeys& paneKeys,
                             const SceneWorkspaceLayoutMetrics& metrics) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace reset is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace reset requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    const auto& workspaceRect = geometry.scopes.workspace;
    if (metrics.workspaceExtent.width != workspaceRect.width ||
        metrics.workspaceExtent.height != workspaceRect.height ||
        metrics.splitterThickness != geometry.splitterThickness) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Workspace reset metrics must describe the observed product geometry",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto defaults,
                    BuildDefaultSceneWorkspaceLayout(*paneRegistry_, paneKeys, metrics));
    workspace::AcceptedState candidate{
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = ToolStationState{},
    };
    const auto isBuiltInPane = [&](const PaneStableKey& pane) {
        return pane == paneKeys.hierarchy || pane == paneKeys.inspector ||
               pane == paneKeys.assetBrowser || pane == paneKeys.console || pane == paneKeys.output;
    };
    for (const auto& descriptor : paneRegistry_->Descriptors()) {
        if (!isBuiltInPane(descriptor.stableKey)) {
            candidate.hidden.panes.push_back({
                .pane = descriptor.stableKey,
                .recovery = DockedPaneRecovery{},
            });
        }
    }

    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::CloseFloatingWindow(const CloseFloatingWindowIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Window close is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !intent.window.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Floating Window close requires an idle initialized Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto candidate, PrepareCloseFloatingWindow(accepted_, intent.window));
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto Session::UpdateFloatingWindowPlacements(std::span<const FloatingWindowPlacement> placements)
    -> Result<void> {
    if (placements.empty()) {
        return Result<void>::Ok();
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Floating Window placement update requires an idle initialized Workspace Session",
            ErrorSubsystem::Editor);
    }

    std::unordered_set<std::uint64_t> updatedWindows;
    workspace::AcceptedState candidate = accepted_;
    bool changed = false;
    for (const auto& placement : placements) {
        const auto& rect = placement.logicalRect;
        if (!placement.window.IsValid() || !std::isfinite(rect.x) || !std::isfinite(rect.y) ||
            !std::isfinite(rect.width) || !std::isfinite(rect.height) || rect.width <= 0.0F ||
            rect.height <= 0.0F || !updatedWindows.insert(placement.window.Value()).second) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Floating Window placement update requires unique valid windows and geometry",
                ErrorSubsystem::Editor);
        }
        auto root = std::ranges::find(candidate.layout.floatingRoots, placement.window,
                                      &FloatingRoot::windowId);
        if (root == candidate.layout.floatingRoots.end()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Floating Window placement update references an unknown Window",
                ErrorSubsystem::Editor);
        }
        const auto& current = root->logicalRect;
        constexpr float kPlacementEpsilon = 0.01F;
        const bool same = std::fabs(current.x - rect.x) <= kPlacementEpsilon &&
                          std::fabs(current.y - rect.y) <= kPlacementEpsilon &&
                          std::fabs(current.width - rect.width) <= kPlacementEpsilon &&
                          std::fabs(current.height - rect.height) <= kPlacementEpsilon;
        if (!same) {
            root->logicalRect = rect;
            changed = true;
        }
    }
    if (!changed) {
        return Result<void>::Ok();
    }
    DUCT_TRY(ValidateAcceptedState(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

void Session::CancelWorkspaceGesture() noexcept {
    gesture_ = std::monostate{};
}

auto Session::SetBottomStripCollapsed(const SetBottomStripCollapsedIntent& intent,
                                      const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip collapse is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip collapse requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    if (accepted_.anchors.bottomStrip.root.has_value() &&
        accepted_.anchors.bottomStrip.collapsed == intent.collapsed) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto candidate,
                    ApplyBottomStripCollapsed(accepted_, *paneRegistry_, geometry, intent.collapsed,
                                              std::nullopt, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto Session::SetContextDeckExpanded(const SetContextDeckExpandedIntent& intent,
                                     const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Context Deck expand is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Context Deck expand requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    if (accepted_.toolStation.contextDeckExpanded == intent.expanded) {
        return Result<void>::Ok();
    }

    workspace::AcceptedState candidate = accepted_;
    candidate.toolStation.contextDeckExpanded = intent.expanded;
    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::AdvanceAcceptedState(workspace::AcceptedState candidate) -> Result<void> {
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace revision cannot advance past its maximum value",
                                 ErrorSubsystem::Editor);
    }
    accepted_ = std::move(candidate);
    ++revision_;
    persistenceDirty_ = true;
    return Result<void>::Ok();
}

auto Session::AcceptCandidate(workspace::AcceptedState candidate) -> Result<void> {
    DUCT_TRY(AdvanceAcceptedState(std::move(candidate)));
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto Session::AcceptValidatedCandidate(workspace::AcceptedState candidate, const Geometry& geometry,
                                       SizeTier sizeTier, std::optional<NodeId> discardedRoot)
    -> Result<void> {
    std::array<NodeId, 1> discardedEmptyPaneTrees{};
    std::span<const NodeId> discardedEmptyPaneTreeSpan;
    if (discardedRoot.has_value()) {
        discardedEmptyPaneTrees.front() = *discardedRoot;
        discardedEmptyPaneTreeSpan = discardedEmptyPaneTrees;
    }
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_, discardedEmptyPaneTreeSpan));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto Session::ApplyResizeCandidate(workspace::AcceptedState candidate) -> Result<void> {
    return AdvanceAcceptedState(std::move(candidate));
}

auto Session::CreatePersistenceSnapshot() const -> PersistenceSnapshot {
    return {.acceptedState = accepted_, .revision = revision_};
}

auto Session::AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void> {
    if (persistedRevision > revision_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Workspace persistence acknowledgement references a future revision",
            ErrorSubsystem::Editor);
    }
    if (persistedRevision == revision_) {
        persistenceDirty_ = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::workspace
