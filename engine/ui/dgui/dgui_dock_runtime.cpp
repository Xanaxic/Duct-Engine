#include "engine/ui/dgui/dgui_dock_runtime.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/dgui/internal/dgui_scoped_dock_layout_internal.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::dgui {

namespace {

template <typename T>
[[nodiscard]] auto DockError(ErrorCode code, std::string message) -> Result<T> {
    return Result<T>::Err(code, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindSemanticNode(const DguiDockTopologySnapshot& snapshot,
                                    DguiDockSemanticNodeId id) -> const DguiDockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindPaneTopology(const DguiDockTopologySnapshot& snapshot, DguiDockPaneId id)
    -> const DguiDockPaneTopology* {
    const auto found = std::find_if(snapshot.panes.begin(), snapshot.panes.end(),
                                    [id](const auto& pane) { return pane.id == id; });
    return found != snapshot.panes.end() ? &*found : nullptr;
}

[[nodiscard]] auto IsSemanticLeaf(const DguiDockTopologySnapshot& snapshot,
                                  DguiDockSemanticNodeId id) -> bool {
    const auto* node = FindSemanticNode(snapshot, id);
    return node != nullptr && std::holds_alternative<DguiDockLeafNode>(node->content);
}

[[nodiscard]] auto ValidateNativeDockContext(const DguiContext& context) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return DockError<void>(ErrorCode::InvalidState,
                               "DGUI dock runtime requires an active frame context");
    }
    if (!detail::HasActiveNativeWindow()) {
        return DockError<void>(ErrorCode::InvalidState,
                               "DGUI dock runtime requires an active DGUI window");
    }
    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock runtime requires native docking to be enabled");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateHostDesc(const DguiDockHostDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.stableId.empty() || desc.topologyRevision == 0) {
        return DockError<void>(
            ErrorCode::InvalidData,
            "DGUI dock host requires valid identity, stable name, and topology revision");
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock host size must be positive and finite");
    }
    if (desc.topology.host != desc.id) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock host and topology identities must match");
    }
    if (desc.tabFont.has_value() &&
        (!desc.tabFont->handle.IsValid() || !std::isfinite(desc.tabFont->sizePx) ||
         desc.tabFont->sizePx <= 0.0F)) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock host tab font must be a valid resolved binding");
    }
    auto topology = ValidateDguiDockTopology(desc.topology);
    if (topology.IsErr()) {
        return topology;
    }

    std::unordered_set<DguiDockSemanticNodeId> constrainedNodes;
    for (const auto& constraint : desc.splitConstraints) {
        auto resolvedLimits =
            ResolveDguiDockSplitExtents(0.0F, constraint.first, constraint.second);
        if (resolvedLimits.IsErr()) {
            return Result<void>::Err(std::move(resolvedLimits).TakeError());
        }
        const auto* node = FindSemanticNode(desc.topology, constraint.node);
        if (!constraint.node.IsValid() || node == nullptr ||
            std::get_if<DguiDockSplitNode>(&node->content) == nullptr) {
            return DockError<void>(
                ErrorCode::InvalidData,
                "DGUI dock split constraints require a unique split node and valid extents");
        }
        if (!constrainedNodes.insert(constraint.node).second) {
            return DockError<void>(ErrorCode::AlreadyExists,
                                   "DGUI dock split node has duplicate extent constraints");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto NativeRect(const ImRect& rect) noexcept -> DguiRect {
    return DguiRect{
        .min = {.x = rect.Min.x, .y = rect.Min.y},
        .max = {.x = rect.Max.x, .y = rect.Max.y},
    };
}

[[nodiscard]] constexpr auto IsValidScrollOwner(DguiDockPaneScrollOwner owner) noexcept -> bool {
    return owner == DguiDockPaneScrollOwner::NativeWindow ||
           owner == DguiDockPaneScrollOwner::PaneContent;
}

[[nodiscard]] auto PointerBelongsToNode(const ImGuiDockNode* node) noexcept -> bool {
    if (node == nullptr || GImGui == nullptr || GImGui->HoveredWindow == nullptr) {
        return false;
    }
    const ImGuiWindow* hovered = GImGui->HoveredWindow;
    return hovered == node->HostWindow || hovered->DockNode == node;
}

[[nodiscard]] auto FindNativeDockTab(ImGuiWindow* window) noexcept -> ImGuiTabItem* {
    if (window == nullptr || window->DockNode == nullptr || window->DockNode->TabBar == nullptr) {
        return nullptr;
    }
    ImGuiTabBar* tabBar = window->DockNode->TabBar;
    const auto tab =
        std::find_if(tabBar->Tabs.begin(), tabBar->Tabs.end(),
                     [window](const ImGuiTabItem& item) { return item.Window == window; });
    return tab != tabBar->Tabs.end() ? &*tab : nullptr;
}

[[nodiscard]] auto NativeDockTabRect(const ImGuiWindow* window, bool fillDockNode) noexcept
    -> std::optional<ImRect> {
    if (window == nullptr || window->DockNode == nullptr || window->DockNode->TabBar == nullptr) {
        return std::nullopt;
    }
    const ImGuiDockNode* node = window->DockNode;
    const ImGuiTabBar* tabBar = node->TabBar;
    const auto tab =
        std::find_if(tabBar->Tabs.begin(), tabBar->Tabs.end(),
                     [window](const ImGuiTabItem& item) { return item.Window == window; });
    if (tab == tabBar->Tabs.end() || tab->Width <= 0.0F) {
        return std::nullopt;
    }
    const float maxX = fillDockNode && tabBar->Tabs.Size == 1
                           ? node->Pos.x + node->Size.x
                           : tabBar->BarRect.Min.x + tab->Offset + tab->Width;
    return ImRect{
        {tabBar->BarRect.Min.x + tab->Offset, tabBar->BarRect.Min.y},
        {maxX, tabBar->BarRect.Max.y},
    };
}

void RequestNativeDockTabFillWidth(ImGuiWindow* window) noexcept {
    ImGuiTabItem* tab = FindNativeDockTab(window);
    if (tab == nullptr || window->DockNode->TabBar->Tabs.Size != 1) {
        return;
    }
    const float width = window->DockNode->Pos.x + window->DockNode->Size.x -
                        window->DockNode->TabBar->BarRect.Min.x - tab->Offset;
    if (std::isfinite(width) && width > 0.0F) {
        // Docking tabs are laid out during DockSpace(), before pane Begin() calls. Persist the
        // requested width here so the next DockSpace() lays out the compact tab to the leaf edge.
        tab->RequestedWidth = width;
    }
}

[[nodiscard]] auto NativeDockTabPressed(const ImGuiWindow* window,
                                        bool fillDockNode = false) noexcept -> bool {
    if (window == nullptr || window->DockNode == nullptr || window->DockNode->TabBar == nullptr ||
        !PointerBelongsToNode(window->DockNode) || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        return false;
    }
    const auto tabRect = NativeDockTabRect(window, fillDockNode);
    return tabRect.has_value() && tabRect->Contains(ImGui::GetIO().MousePos);
}

[[nodiscard]] auto CaptureNativeRectInteraction(const ImRect& rect, const ImGuiDockNode* node,
                                                bool disabled) noexcept -> DguiInteractionResult {
    const bool hovered =
        !disabled && PointerBelongsToNode(node) && rect.Contains(ImGui::GetIO().MousePos);
    return {
        .pressed = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left),
        .contextPressed = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right),
        .doublePressed = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = hovered,
        .active = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left),
    };
}

[[nodiscard]] auto BuildNativePaneName(const DguiDockPaneDesc& desc,
                                       float dockedHorizontalPadding = 0.0F,
                                       bool includeTitle = true) -> std::string {
    std::string name;
    const float spaceWidth = std::max(1.0F, ImGui::CalcTextSize(" ").x);
    if (dockedHorizontalPadding > 0.0F || desc.iconRole.has_value()) {
        float reservedWidth = dockedHorizontalPadding;
        if (desc.iconRole.has_value()) {
            reservedWidth += ImGui::GetFontSize();
            if (includeTitle) {
                reservedWidth += ImGui::GetStyle().ItemInnerSpacing.x;
            }
        }
        name.append(static_cast<std::size_t>(std::ceil(reservedWidth / spaceWidth)), ' ');
    }
    if (includeTitle) {
        name.append(desc.title);
    }
    if (dockedHorizontalPadding > 0.0F) {
        name.append(static_cast<std::size_t>(std::ceil(dockedHorizontalPadding / spaceWidth)), ' ');
    }
    name.append("###");
    name.append(desc.stableWindowId);
    return name;
}

[[nodiscard]] auto DrawNativeDockTabIcon(const DguiContext& context, ImGuiWindow* window,
                                         ui_theme::EditorIconRole role, bool centered)
    -> Result<void> {
    const ui_runtime::UiDrawContext* ui = context.Ui();
    if (ui == nullptr || ui->icons == nullptr || ui->theme == nullptr ||
        ui->theme->Current() == nullptr) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock tab icon requires resolved UI resources");
    }
    const float framebufferScale = std::max(ImGui::GetIO().DisplayFramebufferScale.x,
                                            ImGui::GetIO().DisplayFramebufferScale.y);
    auto iconResult = ui->icons->Icon(role, framebufferScale);
    if (iconResult.IsErr()) {
        return Result<void>::Err(std::move(iconResult).TakeError());
    }
    if (window == nullptr || window->DockNode == nullptr || window->DockNode->TabBar == nullptr) {
        return Result<void>::Ok();
    }
    ImGuiTabBar* tabBar = window->DockNode->TabBar;
    const auto tab =
        std::find_if(tabBar->Tabs.begin(), tabBar->Tabs.end(),
                     [window](const ImGuiTabItem& item) { return item.Window == window; });
    if (tab == tabBar->Tabs.end() || tab->Width <= 0.0F || tabBar->BarRect.GetHeight() <= 0.0F ||
        tabBar->Window == nullptr) {
        return Result<void>::Ok();
    }

    const auto& icon = iconResult.Unwrap();
    const float iconSize = std::min(ImGui::GetFontSize(), tabBar->BarRect.GetHeight() - 4.0F);
    if (iconSize <= 0.0F) {
        return Result<void>::Ok();
    }
    const float tabMinX = tabBar->BarRect.Min.x + tab->Offset;
    const ImVec2 min{
        centered ? tabMinX + (tab->Width - iconSize) * 0.5F
                 : tabMinX + ImGui::GetStyle().FramePadding.x,
        tabBar->BarRect.Min.y + (tabBar->BarRect.GetHeight() - iconSize) * 0.5F,
    };
    const ImVec2 max{min.x + iconSize, min.y + iconSize};
    const auto& theme = *ui->theme->Current();
    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4{
        theme.colors[static_cast<std::size_t>(ui_theme::UiColorRole::TextSecondary)].x,
        theme.colors[static_cast<std::size_t>(ui_theme::UiColorRole::TextSecondary)].y,
        theme.colors[static_cast<std::size_t>(ui_theme::UiColorRole::TextSecondary)].z,
        theme.colors[static_cast<std::size_t>(ui_theme::UiColorRole::TextSecondary)].w,
    });
    tabBar->Window->DrawList->AddImage(static_cast<ImTextureID>(icon.texture.Pack()), min, max,
                                       ImVec2{icon.uv.u0, icon.uv.v0},
                                       ImVec2{icon.uv.u1, icon.uv.v1}, tint);
    return Result<void>::Ok();
}

struct NativePaneObservation {
    DguiDockPaneId pane;
    std::string stableWindowId;
    std::optional<DguiDockSemanticNodeId> preferredNode;
    std::optional<DguiDockSemanticNodeId> resolvedNode;
    ImGuiWindow* window = nullptr;
    ImGuiID nativeNode = 0;
    short dockOrder = 0;
    bool nativeEndRequired = false;
    detail::DguiNativeDockStyleToken nativeStyle{};
    bool nativeStylePushed = false;
    bool beginVisible = false;
    bool fillDockNodeTab = false;
    DguiDockPaneScrollOwner scrollOwner = DguiDockPaneScrollOwner::NativeWindow;
    DguiDockPaneResult result;
};

struct NativeHostRecord {
    std::string stableId;
    ImGuiID nativeDockspace = 0;
    std::uint64_t appliedTopologyRevision = 0;
    DguiDockTopologySnapshot frameInput;
    std::optional<ui_theme::UiFontBinding> tabFont;
    std::optional<DguiDockTopologySnapshot> lastSnapshot;
    std::vector<DguiDockTopologyEvent> pendingEvents;
    std::vector<NativePaneObservation> framePanes;
    bool captureTopology = true;
    bool nativeTopologyAppliedThisFrame = false;
    std::unordered_map<ImGuiID, DguiDockSemanticNodeId> nativeToSemantic;
    std::unordered_map<DguiDockSemanticNodeId, ImGuiID> semanticToNative;
    std::unordered_map<DguiDockPaneId, std::string> restoredPaneStableIds;
    std::optional<detail::DguiScopedDockLayoutRestoreState> restoredLayout;
    bool restoredLayoutPending = false;
};

struct NativeDockSplitBounds {
    ImGuiAxis axis = ImGuiAxis_None;
    float availableExtent = 0.0F;
    float firstMinimum = 0.0F;
    float firstMaximum = 0.0F;
};

[[nodiscard]] auto ResolveNativeDockSplitBounds(const ImGuiDockNode& node,
                                                const DguiDockSplitConstraint& constraint,
                                                float availableExtent)
    -> Result<std::optional<NativeDockSplitBounds>> {
    if (!node.IsSplitNode() || node.ChildNodes[0] == nullptr || node.ChildNodes[1] == nullptr ||
        (node.SplitAxis != ImGuiAxis_X && node.SplitAxis != ImGuiAxis_Y) ||
        !std::isfinite(node.Size[node.SplitAxis]) || node.Size[node.SplitAxis] <= 0.0F ||
        !std::isfinite(node.ChildNodes[0]->Size[node.SplitAxis]) ||
        !std::isfinite(node.ChildNodes[1]->Size[node.SplitAxis]) ||
        !std::isfinite(availableExtent)) {
        return Result<std::optional<NativeDockSplitBounds>>::Ok(std::nullopt);
    }

    auto resolved =
        ResolveDguiDockSplitExtents(availableExtent, constraint.first, constraint.second);
    if (resolved.IsErr()) {
        return Result<std::optional<NativeDockSplitBounds>>::Err(std::move(resolved).TakeError());
    }
    const auto& extents = resolved.Unwrap();

    float firstMinimum = extents.firstMinimum;
    float firstMaximum = extents.firstMaximum;
    if (extents.minimumsCompressed) {
        firstMaximum = firstMinimum;
    } else {
        firstMinimum = std::max(firstMinimum, extents.availableExtent - extents.secondMaximum);
        firstMaximum = std::min(firstMaximum, extents.availableExtent - extents.secondMinimum);
        if (firstMinimum > firstMaximum) {
            const bool firstCentral = node.ChildNodes[0]->HasCentralNodeChild;
            const bool secondCentral = node.ChildNodes[1]->HasCentralNodeChild;
            const float collapsed = firstCentral && !secondCentral ? firstMinimum : firstMaximum;
            firstMinimum = std::clamp(collapsed, 0.0F, extents.availableExtent);
            firstMaximum = firstMinimum;
        }
    }

    return Result<std::optional<NativeDockSplitBounds>>::Ok(NativeDockSplitBounds{
        .axis = node.SplitAxis,
        .availableExtent = extents.availableExtent,
        .firstMinimum = firstMinimum,
        .firstMaximum = firstMaximum,
    });
}

[[nodiscard]] auto ProjectNativeFirstChildExtent(const ImGuiDockNode& node,
                                                 float availableExtent) noexcept -> float {
    const ImGuiAxis axis = node.SplitAxis;
    const ImGuiDockNode* first = node.ChildNodes[0];
    const ImGuiDockNode* second = node.ChildNodes[1];
    availableExtent = std::isfinite(availableExtent) ? std::max(0.0F, availableExtent) : 0.0F;
    const float sizeMinimumEach =
        std::trunc(std::min(availableExtent, ImGui::GetStyle().WindowMinSize[axis] * 2.0F) * 0.5F);

    if (std::isfinite(first->SizeRef[axis]) && first->SizeRef[axis] > 0.0F &&
        second->HasCentralNodeChild) {
        return std::min(availableExtent - sizeMinimumEach, first->SizeRef[axis]);
    }
    if (std::isfinite(second->SizeRef[axis]) && second->SizeRef[axis] > 0.0F &&
        first->HasCentralNodeChild) {
        const float secondExtent =
            std::min(availableExtent - sizeMinimumEach, second->SizeRef[axis]);
        return availableExtent - secondExtent;
    }

    const float firstReference =
        std::isfinite(first->SizeRef[axis]) ? std::max(0.0F, first->SizeRef[axis]) : 0.0F;
    const float secondReference =
        std::isfinite(second->SizeRef[axis]) ? std::max(0.0F, second->SizeRef[axis]) : 0.0F;
    const float firstCurrent =
        std::isfinite(first->Size[axis]) ? std::max(0.0F, first->Size[axis]) : 0.0F;
    const float secondCurrent =
        std::isfinite(second->Size[axis]) ? std::max(0.0F, second->Size[axis]) : 0.0F;
    const float referenceExtent = firstReference + secondReference;
    const float currentExtent = firstCurrent + secondCurrent;
    const float ratio = referenceExtent > 0.0F
                            ? firstReference / referenceExtent
                            : (currentExtent > 0.0F ? firstCurrent / currentExtent : 0.5F);
    return availableExtent * std::clamp(ratio, 0.0F, 1.0F);
}

void RelayoutNativeDockSubtree(ImGuiDockNode& node, ImVec2 position, ImVec2 size) noexcept {
    size.x = std::isfinite(size.x) ? std::max(0.0F, size.x) : 0.0F;
    size.y = std::isfinite(size.y) ? std::max(0.0F, size.y) : 0.0F;
    node.Pos = position;
    node.Size = size;
    if (node.IsLeafNode() || node.ChildNodes[0] == nullptr || node.ChildNodes[1] == nullptr) {
        return;
    }

    ImVec2 firstPosition = position;
    ImVec2 secondPosition = position;
    ImVec2 firstSize = size;
    ImVec2 secondSize = size;
    const ImGuiAxis axis = node.SplitAxis;
    const float availableExtent =
        std::max(0.0F, size[axis] - ImGui::GetStyle().DockingSeparatorSize);
    const float firstExtent =
        std::clamp(ProjectNativeFirstChildExtent(node, availableExtent), 0.0F, availableExtent);
    firstSize[axis] = firstExtent;
    secondSize[axis] = availableExtent - firstExtent;
    secondPosition[axis] += firstExtent + ImGui::GetStyle().DockingSeparatorSize;

    RelayoutNativeDockSubtree(*node.ChildNodes[0], firstPosition, firstSize);
    RelayoutNativeDockSubtree(*node.ChildNodes[1], secondPosition, secondSize);
}

[[nodiscard]] auto NormalizeNativeDockSplitConstraints(NativeHostRecord& host,
                                                       const DguiDockHostDesc& desc)
    -> Result<void> {
    if (desc.splitConstraints.empty()) {
        return Result<void>::Ok();
    }
    ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(host.nativeDockspace);
    if (nativeRoot == nullptr) {
        return Result<void>::Ok();
    }
    RelayoutNativeDockSubtree(*nativeRoot, nativeRoot->Pos, ImVec2{desc.size.x, desc.size.y});

    for (const auto& constraint : desc.splitConstraints) {
        const auto binding = host.semanticToNative.find(constraint.node);
        ImGuiDockNode* nativeNode = binding == host.semanticToNative.end()
                                        ? nullptr
                                        : ImGui::DockBuilderGetNode(binding->second);
        const auto* semanticNode = FindSemanticNode(desc.topology, constraint.node);
        const auto* semanticSplit = semanticNode != nullptr
                                        ? std::get_if<DguiDockSplitNode>(&semanticNode->content)
                                        : nullptr;
        if (nativeNode == nullptr || semanticSplit == nullptr || !nativeNode->IsSplitNode()) {
            continue;
        }
        const ImGuiAxis expectedAxis =
            semanticSplit->axis == DguiDockSplitAxis::Horizontal ? ImGuiAxis_X : ImGuiAxis_Y;
        if (nativeNode->SplitAxis != expectedAxis) {
            continue;
        }

        const float availableExtent =
            std::max(0.0F, nativeNode->Size[expectedAxis] - ImGui::GetStyle().DockingSeparatorSize);
        auto bounds = ResolveNativeDockSplitBounds(*nativeNode, constraint, availableExtent);
        if (bounds.IsErr()) {
            return Result<void>::Err(std::move(bounds).TakeError());
        }
        if (!bounds.Unwrap().has_value()) {
            continue;
        }
        const auto& resolvedBounds = *bounds.Unwrap();

        const float currentFirst = std::isfinite(nativeNode->ChildNodes[0]->Size[expectedAxis])
                                       ? nativeNode->ChildNodes[0]->Size[expectedAxis]
                                       : resolvedBounds.firstMinimum;
        const float constrainedFirst =
            std::clamp(currentFirst, resolvedBounds.firstMinimum, resolvedBounds.firstMaximum);
        if (std::abs(constrainedFirst - currentFirst) <= 0.5F) {
            continue;
        }
        nativeNode->ChildNodes[0]->SizeRef[expectedAxis] = constrainedFirst;
        nativeNode->ChildNodes[1]->SizeRef[expectedAxis] =
            resolvedBounds.availableExtent - constrainedFirst;
        RelayoutNativeDockSubtree(*nativeNode, nativeNode->Pos, nativeNode->Size);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
ClampActiveNativeDockSplitterPointer(NativeHostRecord& host,
                                     std::span<const DguiDockSplitConstraint> constraints)
    -> Result<std::optional<ImVec2>> {
    if (GImGui == nullptr || GImGui->ActiveId == 0 || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        return Result<std::optional<ImVec2>>::Ok(std::nullopt);
    }

    for (const auto& constraint : constraints) {
        const auto binding = host.semanticToNative.find(constraint.node);
        ImGuiDockNode* nativeNode = binding == host.semanticToNative.end()
                                        ? nullptr
                                        : ImGui::DockBuilderGetNode(binding->second);
        const auto* semanticNode = FindSemanticNode(host.frameInput, constraint.node);
        const auto* semanticSplit = semanticNode != nullptr
                                        ? std::get_if<DguiDockSplitNode>(&semanticNode->content)
                                        : nullptr;
        if (nativeNode == nullptr || !nativeNode->IsSplitNode() || semanticSplit == nullptr ||
            nativeNode->HostWindow == nullptr || nativeNode->HostWindow->IDStack.empty()) {
            continue;
        }
        const ImGuiAxis expectedAxis =
            semanticSplit->axis == DguiDockSplitAxis::Horizontal ? ImGuiAxis_X : ImGuiAxis_Y;
        if (nativeNode->SplitAxis != expectedAxis) {
            continue;
        }

        const ImGuiID splitterScope =
            nativeNode->HostWindow->GetID(static_cast<int>(nativeNode->ID));
        const ImGuiID splitterId = ImHashStr("##Splitter", 0, splitterScope);
        if (GImGui->ActiveId != splitterId) {
            continue;
        }

        const ImGuiAxis axis = nativeNode->SplitAxis;
        const float availableExtent =
            nativeNode->ChildNodes[0]->Size[axis] + nativeNode->ChildNodes[1]->Size[axis];
        auto bounds = ResolveNativeDockSplitBounds(*nativeNode, constraint, availableExtent);
        if (bounds.IsErr()) {
            return Result<std::optional<ImVec2>>::Err(std::move(bounds).TakeError());
        }
        if (!bounds.Unwrap().has_value()) {
            continue;
        }
        const auto& resolvedBounds = *bounds.Unwrap();

        const float currentFirst = nativeNode->ChildNodes[0]->Size[axis];
        const float splitterInteractionMinimum =
            nativeNode->ChildNodes[0]->Pos[axis] + currentFirst - GImGui->WindowsBorderHoverPadding;
        const float pointerAnchor = splitterInteractionMinimum + GImGui->ActiveIdClickOffset[axis];
        const float pointerMinimum = pointerAnchor + resolvedBounds.firstMinimum - currentFirst;
        const float pointerMaximum = pointerAnchor + resolvedBounds.firstMaximum - currentFirst;
        const ImVec2 original = ImGui::GetIO().MousePos;
        ImGui::GetIO().MousePos[axis] = std::clamp(original[axis], pointerMinimum, pointerMaximum);
        return Result<std::optional<ImVec2>>::Ok(original);
    }
    return Result<std::optional<ImVec2>>::Ok(std::nullopt);
}

[[nodiscard]] auto FindObservation(NativeHostRecord& host, DguiDockPaneId pane)
    -> NativePaneObservation* {
    const auto found = std::find_if(host.framePanes.begin(), host.framePanes.end(),
                                    [pane](const auto& item) { return item.pane == pane; });
    return found != host.framePanes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindObservation(NativeHostRecord& host, ImGuiWindow* window)
    -> NativePaneObservation* {
    const auto found = std::find_if(host.framePanes.begin(), host.framePanes.end(),
                                    [window](const auto& item) { return item.window == window; });
    return found != host.framePanes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindObservation(const NativeHostRecord& host, ImGuiWindow* window)
    -> const NativePaneObservation* {
    const auto found = std::find_if(host.framePanes.begin(), host.framePanes.end(),
                                    [window](const auto& item) { return item.window == window; });
    return found != host.framePanes.end() ? &*found : nullptr;
}

void ApplyRequestedActiveTabs(NativeHostRecord& host) noexcept {
    ImGuiWindow* focusWindow = nullptr;
    for (const auto& node : host.frameInput.nodes) {
        const auto* leaf = std::get_if<DguiDockLeafNode>(&node.content);
        if (leaf == nullptr || !leaf->activeTab.has_value()) {
            continue;
        }
        auto* observation = FindObservation(host, *leaf->activeTab);
        if (observation == nullptr || observation->window == nullptr ||
            observation->window->DockNode == nullptr) {
            continue;
        }
        ImGuiDockNode* nativeNode = observation->window->DockNode;
        nativeNode->SelectedTabId = observation->window->TabId;
        nativeNode->VisibleWindow = observation->window;
        if (nativeNode->TabBar != nullptr) {
            nativeNode->TabBar->SelectedTabId = observation->window->TabId;
            nativeNode->TabBar->NextSelectedTabId = observation->window->TabId;
            nativeNode->TabBar->NextScrollToTabId = observation->window->TabId;
            nativeNode->TabBar->VisibleTabId = observation->window->TabId;
            if (leaf->tabs.size() > 1) {
                focusWindow = observation->window;
            }
        }
    }
    if (focusWindow != nullptr) {
        ImGui::FocusWindow(focusWindow);
    }
}

[[nodiscard]] auto BindNativeNode(NativeHostRecord& host, ImGuiID native,
                                  DguiDockSemanticNodeId semantic) -> Result<void> {
    const auto nativeFound = host.nativeToSemantic.find(native);
    if (nativeFound != host.nativeToSemantic.end() && nativeFound->second != semantic) {
        return DockError<void>(ErrorCode::AlreadyExists,
                               "Native dock node is already bound to another semantic node");
    }
    const auto semanticFound = host.semanticToNative.find(semantic);
    if (semanticFound != host.semanticToNative.end() && semanticFound->second != native) {
        return DockError<void>(ErrorCode::AlreadyExists,
                               "Semantic dock node is already bound to another native node");
    }
    host.nativeToSemantic[native] = semantic;
    host.semanticToNative[semantic] = native;
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildNativeNode(NativeHostRecord& host, const DguiDockTopologySnapshot& topology,
                                   DguiDockSemanticNodeId semantic, ImGuiID native)
    -> Result<void> {
    const auto* node = FindSemanticNode(topology, semantic);
    if (node == nullptr) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI dock topology references a missing node during native build");
    }
    auto bound = BindNativeNode(host, native, semantic);
    if (bound.IsErr()) {
        return bound;
    }

    if (const auto* split = std::get_if<DguiDockSplitNode>(&node->content)) {
        ImGuiID firstNative = 0;
        ImGuiID secondNative = 0;
        const ImGuiDir direction =
            split->axis == DguiDockSplitAxis::Horizontal ? ImGuiDir_Left : ImGuiDir_Up;
        ImGui::DockBuilderSplitNode(native, direction, split->splitRatio, &firstNative,
                                    &secondNative);
        if (firstNative == 0 || secondNative == 0) {
            return DockError<void>(ErrorCode::InvalidData,
                                   "Native dock split failed to create both children");
        }
        auto first = BuildNativeNode(host, topology, split->firstChild, firstNative);
        if (first.IsErr()) {
            return first;
        }
        return BuildNativeNode(host, topology, split->secondChild, secondNative);
    }

    return Result<void>::Ok();
}

void ClearNativeCentralFlags(ImGuiDockNode* node) noexcept {
    if (node == nullptr) {
        return;
    }
    node->LocalFlags = static_cast<ImGuiDockNodeFlags>(
        node->LocalFlags & ~static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_CentralNode));
    node->LocalFlagsInWindows = static_cast<ImGuiDockNodeFlags>(
        node->LocalFlagsInWindows &
        ~static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_CentralNode));
    node->UpdateMergedFlags();
    ClearNativeCentralFlags(node->ChildNodes[0]);
    ClearNativeCentralFlags(node->ChildNodes[1]);
}

[[nodiscard]] auto ApplyPersistentCentralNode(NativeHostRecord& host,
                                              const DguiDockTopologySnapshot& topology)
    -> Result<void> {
    const DguiDockSemanticNode* persistent = nullptr;
    for (const auto& node : topology.nodes) {
        const auto* leaf = std::get_if<DguiDockLeafNode>(&node.content);
        if (leaf == nullptr || !leaf->persistent) {
            continue;
        }
        if (persistent != nullptr) {
            return DockError<void>(ErrorCode::InvalidData,
                                   "Native dock host supports exactly one persistent central leaf");
        }
        persistent = &node;
    }
    if (persistent == nullptr) {
        return Result<void>::Ok();
    }

    const auto native = host.semanticToNative.find(persistent->id);
    ImGuiDockNode* nativeNode =
        native == host.semanticToNative.end() ? nullptr : ImGui::DockBuilderGetNode(native->second);
    ImGuiDockNode* root = ImGui::DockBuilderGetNode(host.nativeDockspace);
    if (nativeNode == nullptr || root == nullptr || !nativeNode->IsLeafNode()) {
        return DockError<void>(ErrorCode::InvalidData,
                               "Persistent semantic leaf has no native leaf node");
    }
    ClearNativeCentralFlags(root);
    nativeNode->LocalFlags |= ImGuiDockNodeFlags_CentralNode;
    nativeNode->UpdateMergedFlags();
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyNativeTopology(NativeHostRecord& host, const DguiDockHostDesc& desc)
    -> Result<void> {
    ImGui::DockBuilderRemoveNode(host.nativeDockspace);
    ImGui::DockBuilderAddNode(host.nativeDockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(host.nativeDockspace, ImVec2{desc.size.x, desc.size.y});
    host.nativeToSemantic.clear();
    host.semanticToNative.clear();

    if (desc.topology.root.has_value()) {
        auto built =
            BuildNativeNode(host, desc.topology, *desc.topology.root, host.nativeDockspace);
        if (built.IsErr()) {
            return built;
        }
        auto central = ApplyPersistentCentralNode(host, desc.topology);
        if (central.IsErr()) {
            return central;
        }
    }
    ImGui::DockBuilderFinish(host.nativeDockspace);
    host.appliedTopologyRevision = desc.topologyRevision;
    return Result<void>::Ok();
}

void NormalizeNativeLeafTabBars(ImGuiDockNode* node) noexcept {
    if (node == nullptr) {
        return;
    }
    if (node->IsSplitNode()) {
        NormalizeNativeLeafTabBars(node->ChildNodes[0]);
        NormalizeNativeLeafTabBars(node->ChildNodes[1]);
        return;
    }

    constexpr ImGuiDockNodeFlags kHiddenTabFlags =
        static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_AutoHideTabBar) |
        ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_HiddenTabBar;
    node->LocalFlags = static_cast<ImGuiDockNodeFlags>((node->LocalFlags & ~kHiddenTabFlags) |
                                                       ImGuiDockNodeFlags_NoWindowMenuButton);
    node->LocalFlagsInWindows =
        static_cast<ImGuiDockNodeFlags>(node->LocalFlagsInWindows & ~kHiddenTabFlags);
    node->WantHiddenTabBarUpdate = false;
    node->WantHiddenTabBarToggle = false;
    node->UpdateMergedFlags();
}

[[nodiscard]] auto CapturePaneResult(ImGuiWindow* window, DguiDockPaneScrollOwner scrollOwner,
                                     bool fillDockNodeTab)
    -> Result<DguiDockPaneResult> {
    if (window == nullptr || window->Viewport == nullptr) {
        return DockError<DguiDockPaneResult>(
            ErrorCode::InvalidData,
            "DGUI dock pane requires a native window with a platform viewport");
    }
    if (!std::isfinite(window->Viewport->DpiScale) || window->Viewport->DpiScale <= 0.0F) {
        return DockError<DguiDockPaneResult>(ErrorCode::InvalidData,
                                             "DGUI dock pane viewport DPI must be positive");
    }

    const bool docked = window->DockNode != nullptr && window->DockId != 0;
    const bool selected = !docked || window->DockNode->VisibleWindow == window;
    return Result<DguiDockPaneResult>::Ok(DguiDockPaneResult{
        .visible = !window->Hidden && !window->Collapsed && selected,
        .focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        .hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows |
                                          ImGuiHoveredFlags_AllowWhenBlockedByActiveItem),
        .docked = docked,
        .rawFloating = !docked,
        .tabPressed = NativeDockTabPressed(window, fillDockNodeTab),
        .closeRequested = false,
        .contentRect =
            NativeRect(scrollOwner == DguiDockPaneScrollOwner::PaneContent ? window->InnerRect
                                                                           : window->WorkRect),
        .platformViewport = DguiPlatformViewportId{window->Viewport->ID},
        .dpiScale = window->Viewport->DpiScale,
    });
}

} // namespace

struct DguiDockRuntime::Impl {
    ImGuiContext* nativeContext = nullptr;
    std::unordered_map<DguiDockHostId, NativeHostRecord> hosts;
    std::optional<DguiDockHostId> activeHost;
    std::optional<DguiDockPaneId> activePane;
    const DguiContext* activeContext = nullptr;
    std::uint64_t activeHostFrameSerial = 0;
    std::uint64_t activeHostScopeId = 0;
    std::uint64_t activePaneScopeId = 0;
    std::uint64_t nextDynamicSemanticNode = std::uint64_t{1} << 63U;

    [[nodiscard]] auto AllocateSemanticNode(NativeHostRecord& host)
        -> Result<DguiDockSemanticNodeId> {
        for (;;) {
            const std::uint64_t value = nextDynamicSemanticNode++;
            if (value == 0) {
                return DockError<DguiDockSemanticNodeId>(
                    ErrorCode::PoolExhausted,
                    "DGUI dock semantic node identity space has been exhausted");
            }
            const DguiDockSemanticNodeId id{value};
            if (host.semanticToNative.contains(id) ||
                FindSemanticNode(host.frameInput, id) != nullptr) {
                continue;
            }
            return Result<DguiDockSemanticNodeId>::Ok(id);
        }
    }

    [[nodiscard]] auto ResolveNativeSemantic(NativeHostRecord& host, ImGuiDockNode* node, bool root)
        -> Result<DguiDockSemanticNodeId> {
        const auto existing = host.nativeToSemantic.find(node->ID);
        if (existing != host.nativeToSemantic.end()) {
            return Result<DguiDockSemanticNodeId>::Ok(existing->second);
        }

        std::optional<DguiDockSemanticNodeId> candidate;
        if (root && host.frameInput.root.has_value()) {
            candidate = host.frameInput.root;
        }
        if (!candidate.has_value() && node->IsCentralNode()) {
            for (const auto& semanticNode : host.frameInput.nodes) {
                const auto* leaf = std::get_if<DguiDockLeafNode>(&semanticNode.content);
                if (leaf != nullptr && leaf->persistent &&
                    !host.semanticToNative.contains(semanticNode.id)) {
                    candidate = semanticNode.id;
                    break;
                }
            }
        }
        if (!candidate.has_value() && node->IsLeafNode()) {
            for (ImGuiWindow* window : node->Windows) {
                const auto* observation = FindObservation(host, window);
                if (observation != nullptr && observation->preferredNode.has_value() &&
                    !host.semanticToNative.contains(*observation->preferredNode)) {
                    candidate = observation->preferredNode;
                    break;
                }
            }
        }
        if (!candidate.has_value()) {
            auto allocated = AllocateSemanticNode(host);
            if (allocated.IsErr()) {
                return allocated;
            }
            candidate = allocated.Unwrap();
        }

        auto bound = BindNativeNode(host, node->ID, *candidate);
        if (bound.IsErr()) {
            return Result<DguiDockSemanticNodeId>::Err(std::move(bound).TakeError());
        }
        return Result<DguiDockSemanticNodeId>::Ok(*candidate);
    }

    [[nodiscard]] auto ResolveSplitRatio(const NativeHostRecord& host, ImGuiDockNode* node,
                                         DguiDockSemanticNodeId semantic) const -> Result<float> {
        const float parentExtent = node->SplitAxis == ImGuiAxis_X ? node->Size.x : node->Size.y;
        const float childExtent = node->SplitAxis == ImGuiAxis_X ? node->ChildNodes[0]->Size.x
                                                                 : node->ChildNodes[0]->Size.y;
        const float nativeRatio = childExtent / parentExtent;
        if (std::isfinite(nativeRatio) && nativeRatio > 0.0F && nativeRatio < 1.0F) {
            return Result<float>::Ok(nativeRatio);
        }
        const auto* inputNode = FindSemanticNode(host.frameInput, semantic);
        const auto* inputSplit =
            inputNode != nullptr ? std::get_if<DguiDockSplitNode>(&inputNode->content) : nullptr;
        if (inputSplit != nullptr) {
            return Result<float>::Ok(inputSplit->splitRatio);
        }
        return DockError<float>(
            ErrorCode::InvalidData,
            "Native dock split reported invalid geometry and has no semantic ratio");
    }

    [[nodiscard]] auto ExtractNode(NativeHostRecord& host, ImGuiDockNode* nativeNode, bool root,
                                   DguiDockTopologySnapshot& snapshot)
        -> Result<DguiDockSemanticNodeId> {
        auto semantic = ResolveNativeSemantic(host, nativeNode, root);
        if (semantic.IsErr()) {
            return semantic;
        }
        const auto semanticId = semantic.Unwrap();
        DguiDockSemanticNode output{
            .id = semanticId,
            .rect = DguiRect{.min = {.x = nativeNode->Pos.x, .y = nativeNode->Pos.y},
                             .max = {.x = nativeNode->Pos.x + nativeNode->Size.x,
                                     .y = nativeNode->Pos.y + nativeNode->Size.y}},
        };

        if (nativeNode->IsSplitNode()) {
            auto first = ExtractNode(host, nativeNode->ChildNodes[0], false, snapshot);
            if (first.IsErr()) {
                return first;
            }
            auto second = ExtractNode(host, nativeNode->ChildNodes[1], false, snapshot);
            if (second.IsErr()) {
                return second;
            }
            auto ratio = ResolveSplitRatio(host, nativeNode, semanticId);
            if (ratio.IsErr()) {
                return Result<DguiDockSemanticNodeId>::Err(std::move(ratio).TakeError());
            }
            output.content = DguiDockSplitNode{
                .axis = nativeNode->SplitAxis == ImGuiAxis_X ? DguiDockSplitAxis::Horizontal
                                                             : DguiDockSplitAxis::Vertical,
                .firstChild = first.Unwrap(),
                .secondChild = second.Unwrap(),
                .splitRatio = ratio.Unwrap(),
            };
        } else {
            DguiDockLeafNode leaf;
            const auto* inputNode = FindSemanticNode(host.frameInput, semanticId);
            const auto* inputLeaf =
                inputNode != nullptr ? std::get_if<DguiDockLeafNode>(&inputNode->content) : nullptr;
            leaf.persistent =
                nativeNode->IsCentralNode() || (inputLeaf != nullptr && inputLeaf->persistent);

            if (nativeNode->TabBar != nullptr) {
                for (const ImGuiTabItem& tab : nativeNode->TabBar->Tabs) {
                    const auto* observation = FindObservation(host, tab.Window);
                    if (observation != nullptr) {
                        leaf.tabs.push_back(observation->pane);
                    }
                }
            } else {
                std::vector<const NativePaneObservation*> observations;
                for (ImGuiWindow* window : nativeNode->Windows) {
                    const auto* observation = FindObservation(host, window);
                    if (observation != nullptr) {
                        observations.push_back(observation);
                    }
                }
                std::ranges::sort(observations, {}, &NativePaneObservation::dockOrder);
                for (const auto* observation : observations) {
                    leaf.tabs.push_back(observation->pane);
                }
            }

            for (const auto pane : leaf.tabs) {
                auto* observation = FindObservation(host, pane);
                observation->resolvedNode = semanticId;
                if (observation->window != nullptr &&
                    (observation->window->TabId == nativeNode->SelectedTabId ||
                     observation->window == nativeNode->VisibleWindow)) {
                    leaf.activeTab = pane;
                }
            }
            if (!leaf.tabs.empty() && !leaf.activeTab.has_value()) {
                leaf.activeTab = leaf.tabs.front();
            }
            output.content = std::move(leaf);
        }

        snapshot.nodes.push_back(std::move(output));
        return Result<DguiDockSemanticNodeId>::Ok(semanticId);
    }

    [[nodiscard]] auto ExtractTopology(NativeHostRecord& host, DguiDockHostId hostId)
        -> Result<DguiDockTopologySnapshot> {
        DguiDockTopologySnapshot snapshot{.host = hostId};
        ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(host.nativeDockspace);
        if (nativeRoot != nullptr) {
            auto root = ExtractNode(host, nativeRoot, true, snapshot);
            if (root.IsErr()) {
                return Result<DguiDockTopologySnapshot>::Err(std::move(root).TakeError());
            }
            snapshot.root = root.Unwrap();
        }

        for (auto& observation : host.framePanes) {
            if (observation.result.docked && observation.nativeNode != 0) {
                const auto semantic = host.nativeToSemantic.find(observation.nativeNode);
                if (semantic == host.nativeToSemantic.end()) {
                    return DockError<DguiDockTopologySnapshot>(
                        ErrorCode::InvalidData, "Docked native pane has no resolved semantic node");
                }
                observation.resolvedNode = semantic->second;
            }
            std::optional<DguiDockSemanticNodeId> semanticNode = observation.resolvedNode;
            if (!semanticNode.has_value() && observation.preferredNode.has_value() &&
                FindSemanticNode(snapshot, *observation.preferredNode) != nullptr) {
                semanticNode = observation.preferredNode;
            }
            snapshot.panes.push_back(DguiDockPaneTopology{
                .id = observation.pane,
                .semanticNode = semanticNode,
                .docked = observation.result.docked,
                .rawFloating = observation.result.rawFloating,
            });
        }

        auto validation = ValidateDguiDockTopology(snapshot);
        if (validation.IsErr()) {
            return Result<DguiDockTopologySnapshot>::Err(std::move(validation).TakeError());
        }
        return Result<DguiDockTopologySnapshot>::Ok(std::move(snapshot));
    }
};

DguiDockRuntime::DguiDockRuntime() : impl_(std::make_unique<Impl>()) {}
DguiDockRuntime::~DguiDockRuntime() = default;
DguiDockRuntime::DguiDockRuntime(DguiDockRuntime&&) noexcept = default;
auto DguiDockRuntime::operator=(DguiDockRuntime&&) noexcept -> DguiDockRuntime& = default;

auto DguiDockRuntime::BeginHost(const DguiContext& context, const DguiDockHostDesc& desc)
    -> Result<DguiDockHostScope> {
    auto validDesc = ValidateHostDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiDockHostScope>::Err(std::move(validDesc).TakeError());
    }
    auto validContext = ValidateNativeDockContext(context);
    if (validContext.IsErr()) {
        return Result<DguiDockHostScope>::Err(std::move(validContext).TakeError());
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->activeHost.has_value()) {
        return DockError<DguiDockHostScope>(ErrorCode::InvalidState,
                                            "DGUI dock hosts cannot overlap");
    }
    if (impl_->nativeContext != ImGui::GetCurrentContext()) {
        impl_->hosts.clear();
        impl_->nativeContext = ImGui::GetCurrentContext();
    }

    const ImGuiID nativeDockspace =
        ImGui::GetID(desc.stableId.data(), desc.stableId.data() + desc.stableId.size());
    if (nativeDockspace == 0) {
        return DockError<DguiDockHostScope>(ErrorCode::InvalidData,
                                            "DGUI dock host native identity resolved to zero");
    }

    auto& record = impl_->hosts[desc.id];
    if (!record.stableId.empty() && record.stableId != desc.stableId) {
        return DockError<DguiDockHostScope>(
            ErrorCode::InvalidData,
            "DGUI dock host stable identity changed for an existing typed host");
    }
    if (record.restoredLayoutPending &&
        (record.nativeDockspace != nativeDockspace || record.stableId != desc.stableId)) {
        return DockError<DguiDockHostScope>(
            ErrorCode::InvalidData,
            "DGUI restored dock layout does not match the requested host identity");
    }
    record.stableId = desc.stableId;
    record.nativeDockspace = nativeDockspace;
    record.frameInput = desc.topology;
    record.tabFont = desc.tabFont;
    record.framePanes.clear();
    record.captureTopology = desc.captureTopology;
    record.nativeTopologyAppliedThisFrame = false;

    if (record.restoredLayoutPending) {
        if (!record.restoredLayout.has_value()) {
            return DockError<DguiDockHostScope>(ErrorCode::InvalidState,
                                                "DGUI restored dock layout state is unavailable");
        }
        auto applied = detail::ApplyDguiScopedDockLayout(*record.restoredLayout);
        if (applied.IsErr()) {
            return Result<DguiDockHostScope>::Err(std::move(applied).TakeError());
        }
        if (ImGui::DockBuilderGetNode(nativeDockspace) == nullptr) {
            return DockError<DguiDockHostScope>(
                ErrorCode::InvalidData, "DGUI restored dock layout has no native host root");
        }
        record.appliedTopologyRevision = desc.topologyRevision;
        record.restoredLayout.reset();
        record.restoredLayoutPending = false;
        // Treat native restore as an applied topology for this frame. The persisted window
        // settings can carry geometry from another host extent; explicitly re-docking each pane
        // from the authoritative product topology prevents ImGui from materializing it as a raw
        // floating window when the restored host is smaller or larger.
        record.nativeTopologyAppliedThisFrame = true;
    }

    auto nativeStyle = detail::PushNativeDockHostStyle(context, record.tabFont);
    if (nativeStyle.IsErr()) {
        return Result<DguiDockHostScope>::Err(std::move(nativeStyle).TakeError());
    }
    if (desc.initializeNativeTopology && record.appliedTopologyRevision != desc.topologyRevision) {
        auto applied = ApplyNativeTopology(record, desc);
        if (applied.IsErr()) {
            detail::PopNativeDockStyle(nativeStyle.Unwrap());
            return Result<DguiDockHostScope>::Err(std::move(applied).TakeError());
        }
        record.nativeTopologyAppliedThisFrame = true;
    }
    auto normalizedConstraints = NormalizeNativeDockSplitConstraints(record, desc);
    if (normalizedConstraints.IsErr()) {
        detail::PopNativeDockStyle(nativeStyle.Unwrap());
        return Result<DguiDockHostScope>::Err(std::move(normalizedConstraints).TakeError());
    }
    auto constrainedPointer = ClampActiveNativeDockSplitterPointer(record, desc.splitConstraints);
    if (constrainedPointer.IsErr()) {
        detail::PopNativeDockStyle(nativeStyle.Unwrap());
        return Result<DguiDockHostScope>::Err(std::move(constrainedPointer).TakeError());
    }
    ImGui::DockSpace(nativeDockspace, ImVec2{desc.size.x, desc.size.y});
    if (constrainedPointer.Unwrap().has_value()) {
        ImGui::GetIO().MousePos = *constrainedPointer.Unwrap();
    }
    // DockSpace materializes native geometry and may reapply stale SizeRef values after the
    // pre-submit normalization above. Normalize the materialized tree as the authoritative
    // result of this frame as well, so host resize and splitter input converge in one frame.
    normalizedConstraints = NormalizeNativeDockSplitConstraints(record, desc);
    if (normalizedConstraints.IsErr()) {
        detail::PopNativeDockStyle(nativeStyle.Unwrap());
        return Result<DguiDockHostScope>::Err(std::move(normalizedConstraints).TakeError());
    }
    detail::PopNativeDockStyle(nativeStyle.Unwrap());
    NormalizeNativeLeafTabBars(ImGui::DockBuilderGetNode(nativeDockspace));

    auto semanticScope = context.RegisterSemanticScope(DguiSemanticScopeKind::DockHost, false);
    if (semanticScope.IsErr()) {
        return Result<DguiDockHostScope>::Err(std::move(semanticScope).TakeError());
    }

    impl_->activeHost = desc.id;
    impl_->activeContext = &context;
    impl_->activeHostFrameSerial = context.HostFrameSerial();
    impl_->activeHostScopeId = semanticScope.Unwrap();
    DguiDockHostScope scope;
    scope.runtime_ = this;
    scope.host_ = desc.id;
    scope.hostFrameSerial_ = context.HostFrameSerial();
    scope.active_ = true;
    return Result<DguiDockHostScope>::Ok(std::move(scope));
}

auto DguiDockRuntime::BeginPane(const DguiContext& context, const DguiDockPaneDesc& desc)
    -> Result<DguiDockPaneScope> {
    auto validContext = ValidateNativeDockContext(context);
    if (validContext.IsErr()) {
        return Result<DguiDockPaneScope>::Err(std::move(validContext).TakeError());
    }
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != desc.host ||
        impl_->activeHostFrameSerial != context.HostFrameSerial()) {
        return DockError<DguiDockPaneScope>(
            ErrorCode::InvalidState, "DGUI dock pane requires its active host in the same frame");
    }
    if (impl_->activePane.has_value()) {
        return DockError<DguiDockPaneScope>(ErrorCode::InvalidState,
                                            "DGUI dock panes cannot overlap");
    }
    if (!desc.id.IsValid() || desc.title.empty() || desc.stableWindowId.empty() ||
        desc.stableWindowId.find("###") != std::string_view::npos ||
        !IsValidScrollOwner(desc.scrollOwner) ||
        (desc.iconOnlyWhenDocked && !desc.iconRole.has_value())) {
        return DockError<DguiDockPaneScope>(
            ErrorCode::InvalidData,
            "DGUI dock pane requires identity, title, scroll ownership, valid compact-tab "
            "content, and a native-free stable window id");
    }

    auto& host = impl_->hosts.at(desc.host);
    if (FindObservation(host, desc.id) != nullptr) {
        return DockError<DguiDockPaneScope>(ErrorCode::AlreadyExists,
                                            "DGUI dock pane was submitted twice in one frame");
    }
    const auto restoredPane = host.restoredPaneStableIds.find(desc.id);
    if (restoredPane != host.restoredPaneStableIds.end() &&
        restoredPane->second != desc.stableWindowId) {
        return DockError<DguiDockPaneScope>(
            ErrorCode::InvalidData,
            "DGUI restored dock pane identity does not match the submitted pane");
    }
    const auto* inputPane = FindPaneTopology(host.frameInput, desc.id);
    if (inputPane != nullptr && desc.semanticNode.has_value() &&
        inputPane->semanticNode.has_value() && desc.semanticNode != inputPane->semanticNode) {
        return DockError<DguiDockPaneScope>(
            ErrorCode::InvalidData,
            "DGUI dock pane preferred node disagrees with the host topology");
    }
    const auto preferredNode = desc.semanticNode.has_value() ? desc.semanticNode
                               : inputPane != nullptr        ? inputPane->semanticNode
                                                             : std::nullopt;
    if (preferredNode.has_value() && !IsSemanticLeaf(host.frameInput, *preferredNode)) {
        return DockError<DguiDockPaneScope>(
            ErrorCode::InvalidData,
            "DGUI dock pane preferred semantic node must be an existing leaf");
    }

    NativePaneObservation observation{
        .pane = desc.id,
        .stableWindowId = std::string(desc.stableWindowId),
        .preferredNode = preferredNode,
        .scrollOwner = desc.scrollOwner,
    };
    auto semanticScope = context.RegisterSemanticScope(DguiSemanticScopeKind::DockPane, true);
    if (semanticScope.IsErr()) {
        return Result<DguiDockPaneScope>::Err(std::move(semanticScope).TakeError());
    }
    if (desc.open == nullptr || *desc.open) {
        const std::string lookupName = BuildNativePaneName(desc);
        ImGuiWindow* existingWindow = ImGui::FindWindowByName(lookupName.c_str());
        const bool floatingChrome =
            existingWindow != nullptr &&
            (existingWindow->DockNode == nullptr || existingWindow->DockId == 0);
        const bool iconOnlyTab = desc.iconOnlyWhenDocked && !floatingChrome;
        observation.fillDockNodeTab = iconOnlyTab;
        const bool shouldDefaultDock =
            inputPane != nullptr ? inputPane->docked : preferredNode.has_value();
        const auto targetNode = preferredNode.has_value()
                                    ? host.semanticToNative.find(*preferredNode)
                                    : host.semanticToNative.end();
        if (shouldDefaultDock && targetNode != host.semanticToNative.end()) {
            if (host.nativeTopologyAppliedThisFrame) {
                ImGui::DockBuilderDockWindow(lookupName.c_str(), targetNode->second);
            }
            ImGui::SetNextWindowDockID(targetNode->second, ImGuiCond_FirstUseEver);
        }
        auto nativeStyle = detail::PushNativeDockPaneStyle(
            context, host.tabFont,
            floatingChrome ? detail::DguiNativeDockPaneChromeMode::Floating
                           : detail::DguiNativeDockPaneChromeMode::Docked);
        if (nativeStyle.IsErr()) {
            auto closed = context.CloseSemanticScope(semanticScope.Unwrap(),
                                                     DguiSemanticScopeKind::DockPane, true);
            if (closed.IsErr()) {
                return Result<DguiDockPaneScope>::Err(std::move(closed).TakeError());
            }
            return Result<DguiDockPaneScope>::Err(std::move(nativeStyle).TakeError());
        }
        const std::string nativeName =
            BuildNativePaneName(desc, floatingChrome ? 0.0F : ImGui::GetStyle().FramePadding.x,
                                !iconOnlyTab);
        ImGuiWindowFlags nativeFlags = ImGuiWindowFlags_NoCollapse;
        if (desc.scrollOwner == DguiDockPaneScrollOwner::PaneContent) {
            nativeFlags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        }
        bool floatingOpen = true;
        bool* nativeOpen = desc.open;
        if (nativeOpen == nullptr && desc.floatingCloseButton && floatingChrome) {
            nativeOpen = &floatingOpen;
        }
        const bool beginVisible = ImGui::Begin(nativeName.c_str(), nativeOpen, nativeFlags);
        if (desc.scrollOwner == DguiDockPaneScrollOwner::PaneContent) {
            ImGui::SetScrollX(0.0F);
            ImGui::SetScrollY(0.0F);
        }
        observation.beginVisible = beginVisible;
        observation.nativeEndRequired = true;
        observation.nativeStyle = nativeStyle.Unwrap();
        observation.nativeStylePushed = true;
        observation.window = ImGui::GetCurrentWindowRead();
        if (iconOnlyTab) {
            RequestNativeDockTabFillWidth(observation.window);
        }
        auto captured = CapturePaneResult(observation.window, desc.scrollOwner, iconOnlyTab);
        if (captured.IsErr()) {
            ImGui::End();
            detail::PopNativeDockStyle(observation.nativeStyle);
            observation.nativeStylePushed = false;
            auto closed = context.CloseSemanticScope(semanticScope.Unwrap(),
                                                     DguiSemanticScopeKind::DockPane, true);
            if (closed.IsErr()) {
                return Result<DguiDockPaneScope>::Err(std::move(closed).TakeError());
            }
            return Result<DguiDockPaneScope>::Err(std::move(captured).TakeError());
        }
        observation.result = captured.Unwrap();
        observation.result.visible = beginVisible && observation.result.visible;
        observation.result.closeRequested = nativeOpen == &floatingOpen && !floatingOpen;
        if (desc.iconRole.has_value()) {
            auto iconDraw =
                DrawNativeDockTabIcon(context, observation.window, *desc.iconRole, iconOnlyTab);
            if (iconDraw.IsErr()) {
                ImGui::End();
                observation.nativeEndRequired = false;
                detail::PopNativeDockStyle(observation.nativeStyle);
                observation.nativeStylePushed = false;
                auto closed = context.CloseSemanticScope(semanticScope.Unwrap(),
                                                         DguiSemanticScopeKind::DockPane, true);
                if (closed.IsErr()) {
                    return Result<DguiDockPaneScope>::Err(std::move(closed).TakeError());
                }
                return Result<DguiDockPaneScope>::Err(std::move(iconDraw).TakeError());
            }
        }
        observation.nativeNode =
            observation.window->DockNode != nullptr ? observation.window->DockNode->ID : 0;
        observation.dockOrder = observation.window->DockOrder;
    }

    host.framePanes.push_back(std::move(observation));
    impl_->activePane = desc.id;
    impl_->activePaneScopeId = semanticScope.Unwrap();
    DguiDockPaneScope scope;
    scope.runtime_ = this;
    scope.pane_ = desc.id;
    scope.hostFrameSerial_ = context.HostFrameSerial();
    scope.result_ = host.framePanes.back().result;
    scope.active_ = true;
    return Result<DguiDockPaneScope>::Ok(std::move(scope));
}

auto DguiDockRuntime::SubmitTabWellAccessory(const DguiContext& context,
                                             const DguiDockTabWellAccessoryDesc& desc)
    -> Result<DguiDockTabWellAccessoryResult> {
    auto validContext = ValidateNativeDockContext(context);
    if (validContext.IsErr()) {
        return Result<DguiDockTabWellAccessoryResult>::Err(std::move(validContext).TakeError());
    }
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != desc.host ||
        impl_->activeHostFrameSerial != context.HostFrameSerial() ||
        impl_->activePane.has_value()) {
        return DockError<DguiDockTabWellAccessoryResult>(
            ErrorCode::InvalidState,
            "DGUI dock tab-well accessory requires its active host after pane submission");
    }
    if (!desc.semanticNode.IsValid() || !desc.id.IsValid() || !std::isfinite(desc.width) ||
        !std::isfinite(desc.rightInset) || desc.width <= 0.0F || desc.rightInset < 0.0F) {
        return DockError<DguiDockTabWellAccessoryResult>(
            ErrorCode::InvalidData,
            "DGUI dock tab-well accessory requires valid identity and finite geometry");
    }

    auto& host = impl_->hosts.at(desc.host);
    const auto nativeBinding = host.semanticToNative.find(desc.semanticNode);
    ImGuiDockNode* nativeNode = nativeBinding != host.semanticToNative.end()
                                    ? ImGui::DockBuilderGetNode(nativeBinding->second)
                                    : nullptr;
    if (nativeNode == nullptr || nativeNode->TabBar == nullptr ||
        nativeNode->TabBar->BarRect.GetWidth() <= 0.0F ||
        nativeNode->TabBar->BarRect.GetHeight() <= 0.0F) {
        return Result<DguiDockTabWellAccessoryResult>::Ok({});
    }

    const ImGuiTabBar* tabBar = nativeNode->TabBar;
    float tabsEnd = tabBar->BarRect.Min.x;
    for (const ImGuiTabItem& tab : tabBar->Tabs) {
        tabsEnd = std::max(tabsEnd, tabBar->BarRect.Min.x + tab.Offset + tab.Width);
    }
    const float right = tabBar->BarRect.Max.x - desc.rightInset;
    const float left = right - desc.width;
    if (left <= tabsEnd + 2.0F || right <= left) {
        return Result<DguiDockTabWellAccessoryResult>::Ok({
            .tabWellRect = NativeRect(tabBar->BarRect),
        });
    }

    const ImRect nativeRect{{left, tabBar->BarRect.Min.y}, {right, tabBar->BarRect.Max.y}};
    const DguiRect accessoryRect = NativeRect(nativeRect);
    auto recorded = context.RecordSemanticTarget(desc.id.value, DguiSemanticTargetKind::HitTarget,
                                                 accessoryRect);
    if (recorded.IsErr()) {
        return Result<DguiDockTabWellAccessoryResult>::Err(std::move(recorded).TakeError());
    }
    return Result<DguiDockTabWellAccessoryResult>::Ok({
        .tabWellRect = NativeRect(tabBar->BarRect),
        .accessoryRect = accessoryRect,
        .interaction = CaptureNativeRectInteraction(nativeRect, nativeNode, desc.disabled),
        .visible = true,
    });
}

auto DguiDockRuntime::EndPane(DguiDockPaneId pane, std::uint64_t hostFrameSerial)
    -> Result<DguiDockPaneResult> {
    if (!impl_ || !impl_->activeHost.has_value() || !impl_->activePane.has_value() ||
        *impl_->activePane != pane || impl_->activeHostFrameSerial != hostFrameSerial) {
        return DockError<DguiDockPaneResult>(
            ErrorCode::InvalidState,
            "DGUI dock pane scope does not match the active runtime scope");
    }

    auto& host = impl_->hosts.at(*impl_->activeHost);
    auto* observation = FindObservation(host, pane);
    if (observation == nullptr) {
        return DockError<DguiDockPaneResult>(ErrorCode::InvalidState,
                                             "Active DGUI dock pane record is missing");
    }

    Result<DguiDockPaneResult> result = Result<DguiDockPaneResult>::Ok(observation->result);
    if (observation->nativeEndRequired) {
        const bool closeRequested = observation->result.closeRequested;
        auto captured = CapturePaneResult(ImGui::GetCurrentWindowRead(), observation->scrollOwner,
                                          observation->fillDockNodeTab);
        ImGui::End();
        observation->nativeEndRequired = false;
        if (observation->nativeStylePushed) {
            detail::PopNativeDockStyle(observation->nativeStyle);
            observation->nativeStylePushed = false;
        }
        if (captured.IsErr()) {
            result = Result<DguiDockPaneResult>::Err(std::move(captured).TakeError());
        } else {
            observation->result = captured.Unwrap();
            observation->result.visible = observation->beginVisible && observation->result.visible;
            observation->result.closeRequested = closeRequested;
            observation->nativeNode =
                observation->window->DockNode != nullptr ? observation->window->DockNode->ID : 0;
            observation->dockOrder = observation->window->DockOrder;
            result = Result<DguiDockPaneResult>::Ok(observation->result);
        }
    }
    auto closed = impl_->activeContext->CloseSemanticScope(impl_->activePaneScopeId,
                                                           DguiSemanticScopeKind::DockPane, true);
    impl_->activePane.reset();
    impl_->activePaneScopeId = 0;
    if (closed.IsErr()) {
        return Result<DguiDockPaneResult>::Err(std::move(closed).TakeError());
    }
    return result;
}

auto DguiDockRuntime::EndHost(DguiDockHostId host, std::uint64_t hostFrameSerial) -> Result<void> {
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != host ||
        impl_->activeHostFrameSerial != hostFrameSerial || impl_->activePane.has_value()) {
        return DockError<void>(ErrorCode::InvalidState,
                               "DGUI dock host scope does not match the active runtime scope");
    }

    auto& record = impl_->hosts.at(host);
    const auto closeSemanticHost = [this]() {
        return impl_->activeContext->CloseSemanticScope(impl_->activeHostScopeId,
                                                        DguiSemanticScopeKind::DockHost, false);
    };
    if (!record.captureTopology) {
        auto closed = closeSemanticHost();
        impl_->activeHost.reset();
        impl_->activeContext = nullptr;
        impl_->activeHostFrameSerial = 0;
        impl_->activeHostScopeId = 0;
        return closed;
    }
    if (record.nativeTopologyAppliedThisFrame) {
        ApplyRequestedActiveTabs(record);
    }
    auto extracted = impl_->ExtractTopology(record, host);
    auto closed = closeSemanticHost();
    impl_->activeHost.reset();
    impl_->activeContext = nullptr;
    impl_->activeHostFrameSerial = 0;
    impl_->activeHostScopeId = 0;
    if (closed.IsErr()) {
        return closed;
    }
    if (extracted.IsErr()) {
        return Result<void>::Err(std::move(extracted).TakeError());
    }

    const auto& previous =
        record.lastSnapshot.has_value() ? *record.lastSnapshot : record.frameInput;
    auto events = DiffDguiDockTopology(previous, extracted.Unwrap());
    if (events.IsErr()) {
        return Result<void>::Err(std::move(events).TakeError());
    }
    record.pendingEvents.insert(record.pendingEvents.end(), events.Unwrap().begin(),
                                events.Unwrap().end());
    record.lastSnapshot = std::move(extracted).Unwrap();
    return Result<void>::Ok();
}

auto DguiDockRuntime::Topology(DguiDockHostId host) const -> Result<DguiDockTopologySnapshot> {
    if (!impl_ || !host.IsValid()) {
        return DockError<DguiDockTopologySnapshot>(
            ErrorCode::InvalidData, "DGUI dock topology query requires a valid host");
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() || !found->second.lastSnapshot.has_value()) {
        return DockError<DguiDockTopologySnapshot>(
            ErrorCode::InvalidState, "DGUI dock host has no completed topology snapshot");
    }
    return Result<DguiDockTopologySnapshot>::Ok(*found->second.lastSnapshot);
}

auto DguiDockRuntime::ConsumeTopologyEvents(DguiDockHostId host)
    -> Result<std::vector<DguiDockTopologyEvent>> {
    if (!impl_ || !host.IsValid()) {
        return DockError<std::vector<DguiDockTopologyEvent>>(
            ErrorCode::InvalidData, "DGUI dock event query requires a valid host");
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end()) {
        return DockError<std::vector<DguiDockTopologyEvent>>(ErrorCode::InvalidState,
                                                             "DGUI dock event host does not exist");
    }
    auto events = std::move(found->second.pendingEvents);
    found->second.pendingEvents.clear();
    return Result<std::vector<DguiDockTopologyEvent>>::Ok(std::move(events));
}

auto DguiDockRuntime::CaptureLayout(DguiDockHostId host) const -> Result<DguiScopedDockLayoutBlob> {
    if (!impl_ || !host.IsValid() || impl_->activeHost.has_value() ||
        impl_->activePane.has_value()) {
        return DockError<DguiScopedDockLayoutBlob>(
            ErrorCode::InvalidState,
            "DGUI scoped dock capture requires an idle runtime and valid host");
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() || found->second.stableId.empty() ||
        found->second.nativeDockspace == 0 || !found->second.lastSnapshot.has_value()) {
        return DockError<DguiScopedDockLayoutBlob>(
            ErrorCode::InvalidState, "DGUI scoped dock capture requires a completed host frame");
    }
    const auto& record = found->second;
    std::vector<detail::DguiScopedDockNativeNodeBinding> nodes;
    nodes.reserve(record.nativeToSemantic.size());
    for (const auto& [nativeNode, semanticNode] : record.nativeToSemantic) {
        nodes.push_back({.nativeNode = nativeNode, .semanticNode = semanticNode});
    }
    std::ranges::sort(nodes, {}, &detail::DguiScopedDockNativeNodeBinding::nativeNode);

    std::vector<detail::DguiScopedDockNativePaneBinding> panes;
    panes.reserve(record.framePanes.size());
    for (const auto& pane : record.framePanes) {
        panes.push_back({.pane = pane.pane, .stableWindowId = pane.stableWindowId});
    }
    std::ranges::sort(panes, [](const auto& left, const auto& right) {
        return left.pane.Value() < right.pane.Value();
    });
    return detail::CaptureDguiScopedDockLayout({.hostStableId = record.stableId,
                                                .nativeRoot = record.nativeDockspace,
                                                .nodes = nodes,
                                                .panes = panes});
}

auto DguiDockRuntime::RestoreLayout(DguiDockHostId host, const DguiScopedDockLayoutBlob& blob)
    -> Result<void> {
    if (!host.IsValid()) {
        return DockError<void>(ErrorCode::InvalidData,
                               "DGUI scoped dock restore requires a valid host");
    }
    if (ImGui::GetCurrentContext() == nullptr ||
        (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return DockError<void>(
            ErrorCode::InvalidState,
            "DGUI scoped dock restore requires an active native docking context");
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->activeHost.has_value() || impl_->activePane.has_value()) {
        return DockError<void>(ErrorCode::InvalidState,
                               "DGUI scoped dock restore requires an idle runtime");
    }
    if (impl_->nativeContext != ImGui::GetCurrentContext()) {
        impl_->hosts.clear();
        impl_->nativeContext = ImGui::GetCurrentContext();
    }
    if (impl_->hosts.contains(host)) {
        return DockError<void>(ErrorCode::AlreadyExists,
                               "DGUI scoped dock host is already initialized");
    }
    auto restored = detail::RestoreDguiScopedDockLayout(blob);
    if (restored.IsErr()) {
        return Result<void>::Err(std::move(restored).TakeError());
    }
    auto state = std::move(restored).Unwrap();
    NativeHostRecord record;
    record.stableId = blob.hostStableId;
    record.nativeDockspace = state.nativeRoot;
    record.restoredLayout = state;
    record.restoredLayoutPending = true;
    for (const auto& node : state.nodes) {
        auto bound = BindNativeNode(record, node.nativeNode, node.semanticNode);
        if (bound.IsErr()) {
            return bound;
        }
    }
    for (auto& pane : state.panes) {
        record.restoredPaneStableIds.emplace(pane.pane, std::move(pane.stableWindowId));
    }
    impl_->hosts.emplace(host, std::move(record));
    return Result<void>::Ok();
}

auto DguiDockRuntime::Reset() -> Result<void> {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
        return Result<void>::Ok();
    }
    if (impl_->activeHost.has_value() || impl_->activePane.has_value()) {
        return DockError<void>(ErrorCode::InvalidState,
                               "DGUI dock runtime cannot reset with active scopes");
    }
    impl_ = std::make_unique<Impl>();
    return Result<void>::Ok();
}

} // namespace duct::dgui
