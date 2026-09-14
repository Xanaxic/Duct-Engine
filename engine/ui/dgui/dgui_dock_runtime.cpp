#include "engine/ui/dgui/dgui_dock_runtime.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/dgui/internal/dgui_scoped_dock_layout_internal.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::dgui {

namespace {

[[nodiscard]] auto FindSemanticNode(const DockTopologySnapshot& snapshot, DockSemanticNodeId id)
    -> const DockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindPaneTopology(const DockTopologySnapshot& snapshot, DockPaneId id)
    -> const DockPaneTopology* {
    const auto found = std::find_if(snapshot.panes.begin(), snapshot.panes.end(),
                                    [id](const auto& pane) { return pane.id == id; });
    return found != snapshot.panes.end() ? &*found : nullptr;
}

[[nodiscard]] auto IsSemanticLeaf(const DockTopologySnapshot& snapshot, DockSemanticNodeId id)
    -> bool {
    const auto* node = FindSemanticNode(snapshot, id);
    return node != nullptr && std::holds_alternative<DockLeafNode>(node->content);
}

[[nodiscard]] auto ValidateNativeDockContext(const Context& context) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI dock runtime requires an active frame context",
                                 ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI dock runtime requires an active DGUI window",
                                 ErrorSubsystem::Editor);
    }
    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock runtime requires native docking to be enabled",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateHostDesc(const DockHostDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.stableId.empty() || desc.topologyRevision == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI dock host requires valid identity, stable name, and topology revision",
            ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock host size must be positive and finite",
                                 ErrorSubsystem::Editor);
    }
    if (desc.topology.host != desc.id) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock host and topology identities must match",
                                 ErrorSubsystem::Editor);
    }
    if (desc.tabFont.has_value() &&
        (!desc.tabFont->handle.IsValid() || !std::isfinite(desc.tabFont->sizePx) ||
         desc.tabFont->sizePx <= 0.0F)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock host tab font must be a valid resolved binding",
                                 ErrorSubsystem::Editor);
    }
    if (desc.splitResize.has_value() &&
        ((desc.splitResize->axis != DockSplitAxis::Horizontal &&
          desc.splitResize->axis != DockSplitAxis::Vertical) ||
         !std::isfinite(desc.splitResize->minimumPaneExtentLogical) ||
         desc.splitResize->minimumPaneExtentLogical <= 0.0F)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI dock split resize policy requires a valid axis and positive logical floor",
            ErrorSubsystem::Editor);
    }
    auto topology = ValidateDockTopology(desc.topology);
    if (topology.IsErr()) {
        return topology;
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto NativeRect(const ImRect& rect) noexcept -> Rect {
    return Rect{
        .min = {.x = rect.Min.x, .y = rect.Min.y},
        .max = {.x = rect.Max.x, .y = rect.Max.y},
    };
}

[[nodiscard]] constexpr auto IsValidScrollOwner(DockPaneScrollOwner owner) noexcept -> bool {
    return owner == DockPaneScrollOwner::NativeWindow || owner == DockPaneScrollOwner::PaneContent;
}

[[nodiscard]] auto NativeHostFlags(DockHostCapability capabilities) noexcept -> ImGuiDockNodeFlags {
    ImGuiDockNodeFlags flags = ImGuiDockNodeFlags_None;
    if (!HasFlag(capabilities, DockHostCapability::UserSplit)) {
        flags |= ImGuiDockNodeFlags_NoDockingSplit;
    }
    if (!HasFlag(capabilities, DockHostCapability::NativeTabExtraction)) {
        flags |= ImGuiDockNodeFlags_NoUndocking;
    }
    return flags;
}

[[nodiscard]] auto PointerBelongsToNode(const ImGuiDockNode* node) noexcept -> bool {
    if (node == nullptr || GImGui == nullptr || GImGui->HoveredWindow == nullptr) {
        return false;
    }
    const ImGuiWindow* hovered = GImGui->HoveredWindow;
    return hovered == node->HostWindow || hovered->DockNode == node;
}

[[nodiscard]] auto NativeDockTabRect(const ImGuiWindow* window) noexcept -> std::optional<ImRect> {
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
    const float maxX = tabBar->BarRect.Min.x + tab->Offset + tab->Width;
    return ImRect{
        {tabBar->BarRect.Min.x + tab->Offset, tabBar->BarRect.Min.y},
        {maxX, tabBar->BarRect.Max.y},
    };
}

[[nodiscard]] auto NativeDockTabPressed(const ImGuiWindow* window) noexcept -> bool {
    if (window == nullptr || window->DockNode == nullptr || window->DockNode->TabBar == nullptr ||
        !PointerBelongsToNode(window->DockNode)) {
        return false;
    }
    const auto tabRect = NativeDockTabRect(window);
    const bool hovered = tabRect.has_value() && tabRect->Contains(ImGui::GetIO().MousePos);
    return detail::CaptureNativePointerInteraction(hovered).pressed;
}

[[nodiscard]] auto CaptureNativeRectInteraction(const ImRect& rect, const ImGuiDockNode* node,
                                                bool disabled) noexcept -> InteractionResult {
    const bool hovered =
        !disabled && PointerBelongsToNode(node) && rect.Contains(ImGui::GetIO().MousePos);
    return detail::CaptureNativePointerInteraction(hovered, disabled);
}

[[nodiscard]] auto BuildNativePaneName(const DockPaneDesc& desc,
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

[[nodiscard]] auto DrawNativeDockTabIcon(const Context& context, ImGuiWindow* window,
                                         ui_theme::EditorIconRole role, bool centered)
    -> Result<void> {
    const ui_runtime::UiDrawContext* ui = detail::ContextAccess::DrawContext(context);
    if (ui == nullptr || ui->icons == nullptr || ui->theme == nullptr ||
        ui->theme->Current() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock tab icon requires resolved UI resources",
                                 ErrorSubsystem::Editor);
    }
    auto iconResult = ui->icons->Icon(role, ui->scale.fontRasterScale);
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
        theme.colors[static_cast<std::size_t>(ui_theme::ColorRole::TextSecondary)].x,
        theme.colors[static_cast<std::size_t>(ui_theme::ColorRole::TextSecondary)].y,
        theme.colors[static_cast<std::size_t>(ui_theme::ColorRole::TextSecondary)].z,
        theme.colors[static_cast<std::size_t>(ui_theme::ColorRole::TextSecondary)].w,
    });
    tabBar->Window->DrawList->AddImage(static_cast<ImTextureID>(icon.texture.Pack()), min, max,
                                       ImVec2{icon.uv.u0, icon.uv.v0},
                                       ImVec2{icon.uv.u1, icon.uv.v1}, tint);
    return Result<void>::Ok();
}

struct NativePaneObservation {
    DockPaneId pane;
    std::string stableWindowId;
    std::optional<DockSemanticNodeId> preferredNode;
    std::optional<DockSemanticNodeId> resolvedNode;
    ImGuiWindow* window = nullptr;
    ImGuiID nativeNode = 0;
    short dockOrder = 0;
    bool nativeEndRequired = false;
    detail::NativeDockStyleToken nativeStyle{};
    bool nativeStylePushed = false;
    bool beginVisible = false;
    DockPaneScrollOwner scrollOwner = DockPaneScrollOwner::NativeWindow;
    DockPaneResult result;
};

struct NativeDockDragIdentity {
    DockPaneId sourcePane{};
    DockSemanticNodeId sourceNode{};
    std::optional<DockPaneId> targetPane{};
    std::optional<DockSemanticNodeId> targetNode{};
};

struct NativeHostRecord {
    std::string stableId;
    ImGuiID nativeDockspace = 0;
    ImGuiWindowClass windowClass{};
    std::optional<DockHostCapability> boundCapabilities;
    std::uint64_t appliedTopologyRevision = 0;
    DockTopologySnapshot frameInput;
    std::optional<ui_theme::FontBinding> tabFont;
    std::optional<DockTopologySnapshot> lastSnapshot;
    std::vector<DockTopologyEvent> pendingEvents;
    std::vector<NativePaneObservation> framePanes;
    bool captureTopology = true;
    bool nativeTopologyAppliedThisFrame = false;
    bool nativeRematerializationPending = false;
    std::optional<NativeDockDragIdentity> nativeDragIdentity;
    std::unordered_map<ImGuiID, DockSemanticNodeId> nativeToSemantic;
    std::unordered_map<DockSemanticNodeId, ImGuiID> semanticToNative;
    std::unordered_map<DockPaneId, std::string> restoredPaneStableIds;
    std::optional<detail::ScopedDockLayoutRestoreState> restoredLayout;
    bool restoredLayoutPending = false;
    bool restoredTopologyAwaitingFirstBegin = false;
};

[[nodiscard]] auto FindObservation(NativeHostRecord& host, DockPaneId pane)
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

[[nodiscard]] auto NativeNodeBelongsToHost(const ImGuiDockNode* node,
                                           ImGuiID nativeDockspace) noexcept -> bool;

[[nodiscard]] auto NativeWindowDragPayload() noexcept -> ImGuiWindow* {
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    if (payload == nullptr || !payload->IsDataType(IMGUI_PAYLOAD_TYPE_WINDOW) ||
        payload->Data == nullptr || payload->DataSize != sizeof(ImGuiWindow*)) {
        return nullptr;
    }
    return *static_cast<ImGuiWindow**>(payload->Data);
}

[[nodiscard]] auto FindDraggedObservation(NativeHostRecord& host, ImGuiWindow* payloadWindow)
    -> NativePaneObservation* {
    if (payloadWindow == nullptr) {
        return nullptr;
    }
    if (auto* direct = FindObservation(host, payloadWindow); direct != nullptr) {
        return direct;
    }

    NativePaneObservation* match = nullptr;
    const ImGuiDockNode* payloadRoot = payloadWindow->DockNodeAsHost;
    if (payloadRoot == nullptr) {
        return nullptr;
    }
    for (auto& observation : host.framePanes) {
        if (observation.window == nullptr || observation.window->DockNode == nullptr ||
            !NativeNodeBelongsToHost(observation.window->DockNode, payloadRoot->ID)) {
            continue;
        }
        if (match != nullptr) {
            return nullptr;
        }
        match = &observation;
    }
    return match;
}

[[nodiscard]] auto NativeDragInvolvesHost(const NativeHostRecord& host) noexcept -> bool {
    ImGuiWindow* payloadWindow = NativeWindowDragPayload();
    if (payloadWindow == nullptr) {
        return false;
    }
    if (payloadWindow->DockNode != nullptr &&
        NativeNodeBelongsToHost(payloadWindow->DockNode, host.nativeDockspace)) {
        return true;
    }

    const ImGuiDockNode* payloadRoot = payloadWindow->DockNodeAsHost;
    for (const auto& observation : host.framePanes) {
        if (observation.window == payloadWindow) {
            return true;
        }
        if (payloadRoot != nullptr && observation.window != nullptr &&
            observation.window->DockNode != nullptr &&
            NativeNodeBelongsToHost(observation.window->DockNode, payloadRoot->ID)) {
            return true;
        }
    }
    return false;
}

void PruneNativeBindings(NativeHostRecord& host, const DockTopologySnapshot& topology) noexcept {
    std::unordered_set<DockSemanticNodeId> retained;
    retained.reserve(topology.nodes.size());
    for (const auto& node : topology.nodes) {
        retained.insert(node.id);
    }
    std::erase_if(host.nativeToSemantic,
                  [&](const auto& binding) { return !retained.contains(binding.second); });
    std::erase_if(host.semanticToNative,
                  [&](const auto& binding) { return !retained.contains(binding.first); });
}

[[nodiscard]] auto FindDropTargetObservation(NativeHostRecord& host,
                                             const NativePaneObservation& source)
    -> NativePaneObservation* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    const ImVec2 mouse = GImGui->IO.MousePos;
    NativePaneObservation* match = nullptr;
    ImGuiDockNode* matchedNode = nullptr;
    for (auto& observation : host.framePanes) {
        if (observation.pane == source.pane || observation.window == nullptr ||
            observation.window->DockNode == nullptr || !observation.result.docked ||
            observation.result.rawFloating ||
            !NativeNodeBelongsToHost(observation.window->DockNode, host.nativeDockspace)) {
            continue;
        }
        ImGuiDockNode* node = observation.window->DockNode;
        const ImRect nodeRect{node->Pos,
                              ImVec2{node->Pos.x + node->Size.x, node->Pos.y + node->Size.y}};
        if (!nodeRect.Contains(mouse)) {
            continue;
        }
        if (matchedNode != nullptr && matchedNode != node) {
            return nullptr;
        }
        matchedNode = node;
        if (node->VisibleWindow == observation.window || match == nullptr) {
            match = &observation;
        }
    }
    return match;
}

void UpdateNativeDragIdentity(NativeHostRecord& host) noexcept {
    NativePaneObservation* source = FindDraggedObservation(host, NativeWindowDragPayload());
    if (source == nullptr || !source->preferredNode.has_value() ||
        !IsSemanticLeaf(host.frameInput, *source->preferredNode)) {
        return;
    }

    if (!host.nativeDragIdentity.has_value() ||
        host.nativeDragIdentity->sourcePane != source->pane ||
        host.nativeDragIdentity->sourceNode != *source->preferredNode) {
        host.nativeDragIdentity = NativeDockDragIdentity{
            .sourcePane = source->pane,
            .sourceNode = *source->preferredNode,
            .targetPane = {},
            .targetNode = {},
        };
    }

    NativePaneObservation* target = FindDropTargetObservation(host, *source);
    if (target == nullptr || !target->preferredNode.has_value() ||
        !IsSemanticLeaf(host.frameInput, *target->preferredNode)) {
        return;
    }
    host.nativeDragIdentity->targetPane = target->pane;
    host.nativeDragIdentity->targetNode = *target->preferredNode;
}

void ApplyRequestedActiveTabs(NativeHostRecord& host) noexcept {
    ImGuiWindow* focusWindow = nullptr;
    for (const auto& node : host.frameInput.nodes) {
        const auto* leaf = std::get_if<DockLeafNode>(&node.content);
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
                                  DockSemanticNodeId semantic) -> Result<void> {
    const auto nativeFound = host.nativeToSemantic.find(native);
    if (nativeFound != host.nativeToSemantic.end() && nativeFound->second != semantic) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Native dock node is already bound to another semantic node",
                                 ErrorSubsystem::Editor);
    }
    const auto semanticFound = host.semanticToNative.find(semantic);
    if (semanticFound != host.semanticToNative.end() && semanticFound->second != native) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Semantic dock node is already bound to another native node",
                                 ErrorSubsystem::Editor);
    }
    host.nativeToSemantic[native] = semantic;
    host.semanticToNative[semantic] = native;
    return Result<void>::Ok();
}

[[nodiscard]] auto FindKnownSemanticNode(const NativeHostRecord& host,
                                         DockSemanticNodeId id) noexcept
    -> const DockSemanticNode* {
    if (const auto* input = FindSemanticNode(host.frameInput, id); input != nullptr) {
        return input;
    }
    return host.lastSnapshot.has_value() ? FindSemanticNode(*host.lastSnapshot, id) : nullptr;
}

[[nodiscard]] auto SemanticShapeMatchesNativeNode(const NativeHostRecord& host,
                                                  DockSemanticNodeId semantic,
                                                  const ImGuiDockNode& native) noexcept -> bool {
    const auto* known = FindKnownSemanticNode(host, semantic);
    if (known == nullptr) {
        return false;
    }
    return native.IsSplitNode() == std::holds_alternative<DockSplitNode>(known->content);
}

[[nodiscard]] auto BuildNativeNode(NativeHostRecord& host, const DockTopologySnapshot& topology,
                                   DockSemanticNodeId semantic, ImGuiID native) -> Result<void> {
    const auto* node = FindSemanticNode(topology, semantic);
    if (node == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock topology references a missing node during native build",
                                 ErrorSubsystem::Editor);
    }
    auto bound = BindNativeNode(host, native, semantic);
    if (bound.IsErr()) {
        return bound;
    }

    if (const auto* split = std::get_if<DockSplitNode>(&node->content)) {
        ImGuiID firstNative = 0;
        ImGuiID secondNative = 0;
        const ImGuiDir direction =
            split->axis == DockSplitAxis::Horizontal ? ImGuiDir_Left : ImGuiDir_Up;
        ImGui::DockBuilderSplitNode(native, direction, split->splitRatio, &firstNative,
                                    &secondNative);
        if (firstNative == 0 || secondNative == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native dock split failed to create both children",
                                     ErrorSubsystem::Editor);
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
                                              const DockTopologySnapshot& topology)
    -> Result<void> {
    const DockSemanticNode* persistent = nullptr;
    for (const auto& node : topology.nodes) {
        const auto* leaf = std::get_if<DockLeafNode>(&node.content);
        if (leaf == nullptr || !leaf->persistent) {
            continue;
        }
        if (persistent != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Native dock host supports exactly one persistent central leaf",
                ErrorSubsystem::Editor);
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Persistent semantic leaf has no native leaf node",
                                 ErrorSubsystem::Editor);
    }
    ClearNativeCentralFlags(root);
    nativeNode->LocalFlags |= ImGuiDockNodeFlags_CentralNode;
    nativeNode->UpdateMergedFlags();
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyNativeTopology(NativeHostRecord& host, const DockHostDesc& desc)
    -> Result<void> {
    ImGui::DockBuilderRemoveNode(host.nativeDockspace);
    ImGui::DockBuilderAddNode(host.nativeDockspace,
                              ImGuiDockNodeFlags_DockSpace | NativeHostFlags(desc.capabilities));
    ImGui::DockBuilderSetNodeSize(host.nativeDockspace, ImVec2{desc.size.x, desc.size.y});
    host.nativeToSemantic.clear();
    host.semanticToNative.clear();
    host.nativeDragIdentity.reset();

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

[[nodiscard]] auto NativeNodeBelongsToHost(const ImGuiDockNode* node,
                                           ImGuiID nativeDockspace) noexcept -> bool {
    while (node != nullptr && node->ParentNode != nullptr) {
        node = node->ParentNode;
    }
    return node != nullptr && node->ID == nativeDockspace;
}

[[nodiscard]] auto CapturePaneResult(ImGuiWindow* window, DockPaneScrollOwner scrollOwner,
                                     ImGuiID nativeDockspace) noexcept -> DockPaneResult {
    if (window == nullptr) {
        return {};
    }

    const bool nativeDockNode = window->DockNode != nullptr && window->DockId != 0;
    const bool docked =
        nativeDockNode && NativeNodeBelongsToHost(window->DockNode, nativeDockspace);
    const bool selected = !nativeDockNode || window->DockNode->VisibleWindow == window;
    const bool visible = !window->Hidden && !window->Collapsed && selected;
    Rect contentRect = NativeRect(
        scrollOwner == DockPaneScrollOwner::PaneContent ? window->InnerRect : window->WorkRect);
    const bool finiteRect = IsFiniteRect(contentRect);
    if (!finiteRect) {
        contentRect = {};
    } else {
        contentRect.max.x = std::max(contentRect.min.x, contentRect.max.x);
        contentRect.max.y = std::max(contentRect.min.y, contentRect.max.y);
    }

    const bool validViewport = window->Viewport != nullptr;
    const float dpiScale = validViewport ? window->Viewport->DpiScale : 0.0F;
    const bool validDpi = std::isfinite(dpiScale) && dpiScale > 0.0F;
    const bool finitePaneExtent = std::isfinite(window->Size.x) && std::isfinite(window->Size.y);
    const auto presentation = !visible ? DockPanePresentationState::Hidden
                              : validViewport && validDpi && finitePaneExtent
                                  ? DockPanePresentationState::Ready
                                  : DockPanePresentationState::Transitioning;
    return DockPaneResult{
        .presentation = presentation,
        .visible = visible,
        .focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        .hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows |
                                          ImGuiHoveredFlags_AllowWhenBlockedByActiveItem),
        .docked = docked,
        .rawFloating = !docked,
        .tabPressed = NativeDockTabPressed(window),
        .closeRequested = false,
        .contentRect = contentRect,
        .platformViewport =
            validViewport ? PlatformViewportId{window->Viewport->ID} : PlatformViewportId{},
        .dpiScale = validDpi ? dpiScale : 0.0F,
    };
}

} // namespace

struct DockRuntime::Impl {
    ImGuiContext* nativeContext = nullptr;
    std::unordered_map<DockHostId, NativeHostRecord> hosts;
    std::optional<DockHostId> activeHost;
    std::optional<DockPaneId> activePane;
    const Context* activeContext = nullptr;
    std::uint64_t activeHostFrameSerial = 0;
    std::uint64_t activeHostScopeId = 0;
    std::uint64_t activePaneScopeId = 0;
    std::uint64_t nextDynamicSemanticNode = std::uint64_t{1} << 63U;
    std::optional<Error> deferredCleanupError;

    void RecordCleanupFailure(Result<void> failure) noexcept {
        if (failure.IsErr() && !deferredCleanupError.has_value()) {
            deferredCleanupError =
                std::move(failure).TakeError().WithContext("DGUI dock scope rollback failed");
        }
    }

    [[nodiscard]] auto AllocateSemanticNode(NativeHostRecord& host) -> Result<DockSemanticNodeId> {
        for (;;) {
            const std::uint64_t value = nextDynamicSemanticNode++;
            if (value == 0) {
                return Result<DockSemanticNodeId>::Err(
                    ErrorCode::PoolExhausted,
                    "DGUI dock semantic node identity space has been exhausted",
                    ErrorSubsystem::Editor);
            }
            const DockSemanticNodeId id{value};
            if (host.semanticToNative.contains(id) ||
                FindSemanticNode(host.frameInput, id) != nullptr) {
                continue;
            }
            return Result<DockSemanticNodeId>::Ok(id);
        }
    }

    [[nodiscard]] auto
    ResolveNativeSemantic(NativeHostRecord& host,
                          const std::unordered_map<ImGuiID, DockSemanticNodeId>& bindingHints,
                          ImGuiDockNode* node, bool root) -> Result<DockSemanticNodeId> {
        std::optional<DockSemanticNodeId> candidate;
        const auto available = [&](DockSemanticNodeId semantic) {
            return !host.semanticToNative.contains(semantic) &&
                   SemanticShapeMatchesNativeNode(host, semantic, *node);
        };
        if (node->IsLeafNode() && host.nativeDragIdentity.has_value() &&
            host.nativeDragIdentity->targetPane.has_value() &&
            host.nativeDragIdentity->targetNode.has_value()) {
            const auto* target = FindObservation(host, *host.nativeDragIdentity->targetPane);
            if (target != nullptr && target->result.docked && target->nativeNode == node->ID &&
                available(*host.nativeDragIdentity->targetNode)) {
                candidate = host.nativeDragIdentity->targetNode;
            }
        }
        if (!candidate.has_value() && root && host.frameInput.root.has_value() &&
            available(*host.frameInput.root)) {
            candidate = host.frameInput.root;
        }
        const auto hinted = bindingHints.find(node->ID);
        if (!candidate.has_value() && hinted != bindingHints.end() && available(hinted->second)) {
            candidate = hinted->second;
        }
        if (!candidate.has_value() && node->IsCentralNode()) {
            for (const auto& semanticNode : host.frameInput.nodes) {
                const auto* leaf = std::get_if<DockLeafNode>(&semanticNode.content);
                if (leaf != nullptr && leaf->persistent && available(semanticNode.id)) {
                    candidate = semanticNode.id;
                    break;
                }
            }
        }
        if (!candidate.has_value() && node->IsLeafNode()) {
            for (ImGuiWindow* window : node->Windows) {
                const auto* observation = FindObservation(host, window);
                if (observation != nullptr && observation->preferredNode.has_value() &&
                    available(*observation->preferredNode)) {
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

        DUCT_TRY(BindNativeNode(host, node->ID, *candidate));
        return Result<DockSemanticNodeId>::Ok(*candidate);
    }

    [[nodiscard]] auto ResolveSplitRatio(const NativeHostRecord& host, ImGuiDockNode* node,
                                         DockSemanticNodeId semantic) const noexcept -> float {
        const float parentExtent = node->SplitAxis == ImGuiAxis_X ? node->Size.x : node->Size.y;
        const float childExtent = node->SplitAxis == ImGuiAxis_X ? node->ChildNodes[0]->Size.x
                                                                 : node->ChildNodes[0]->Size.y;
        const float nativeRatio = childExtent / parentExtent;
        if (std::isfinite(nativeRatio) && nativeRatio > 0.0F && nativeRatio < 1.0F) {
            return nativeRatio;
        }
        const auto* inputNode = FindSemanticNode(host.frameInput, semantic);
        const auto* inputSplit =
            inputNode != nullptr ? std::get_if<DockSplitNode>(&inputNode->content) : nullptr;
        if (inputSplit != nullptr) {
            return inputSplit->splitRatio;
        }
        const float firstReference = node->ChildNodes[0]->SizeRef[node->SplitAxis];
        const float secondReference = node->ChildNodes[1]->SizeRef[node->SplitAxis];
        const float referenceSum = firstReference + secondReference;
        const float referenceRatio = firstReference / referenceSum;
        return std::isfinite(referenceRatio) && referenceRatio > 0.0F && referenceRatio < 1.0F
                   ? referenceRatio
                   : 0.5F;
    }

    [[nodiscard]] auto
    ExtractNode(NativeHostRecord& host,
                const std::unordered_map<ImGuiID, DockSemanticNodeId>& bindingHints,
                ImGuiDockNode* nativeNode, bool root, DockTopologySnapshot& snapshot)
        -> Result<DockSemanticNodeId> {
        auto semantic = ResolveNativeSemantic(host, bindingHints, nativeNode, root);
        if (semantic.IsErr()) {
            return semantic;
        }
        const auto semanticId = semantic.Unwrap();
        DockSemanticNode output;
        output.id = semanticId;
        output.rect = Rect{.min = {.x = nativeNode->Pos.x, .y = nativeNode->Pos.y},
                           .max = {.x = nativeNode->Pos.x + nativeNode->Size.x,
                                   .y = nativeNode->Pos.y + nativeNode->Size.y}};
        if (nativeNode->IsSplitNode()) {
            auto first =
                ExtractNode(host, bindingHints, nativeNode->ChildNodes[0], false, snapshot);
            if (first.IsErr()) {
                return first;
            }
            auto second =
                ExtractNode(host, bindingHints, nativeNode->ChildNodes[1], false, snapshot);
            if (second.IsErr()) {
                return second;
            }
            output.content = DockSplitNode{
                .axis = nativeNode->SplitAxis == ImGuiAxis_X ? DockSplitAxis::Horizontal
                                                             : DockSplitAxis::Vertical,
                .firstChild = first.Unwrap(),
                .secondChild = second.Unwrap(),
                .splitRatio = ResolveSplitRatio(host, nativeNode, semanticId),
            };
        } else {
            DockLeafNode leaf;
            const auto* inputNode = FindSemanticNode(host.frameInput, semanticId);
            const auto* inputLeaf =
                inputNode != nullptr ? std::get_if<DockLeafNode>(&inputNode->content) : nullptr;
            // ImGui always owns a native central node, but semantic persistence is a product
            // contract. Only a product-declared central/drop-target leaf survives while empty.
            leaf.persistent = inputLeaf != nullptr && inputLeaf->persistent;

            std::unordered_set<DockPaneId> includedPanes;
            const auto appendObservation = [&](const NativePaneObservation* observation) {
                if (observation != nullptr && observation->result.docked &&
                    observation->nativeNode == nativeNode->ID &&
                    includedPanes.insert(observation->pane).second) {
                    leaf.tabs.push_back(observation->pane);
                }
            };
            if (nativeNode->TabBar != nullptr) {
                for (const ImGuiTabItem& tab : nativeNode->TabBar->Tabs) {
                    appendObservation(FindObservation(host, tab.Window));
                }
            }
            std::vector<const NativePaneObservation*> nativeWindows;
            for (ImGuiWindow* window : nativeNode->Windows) {
                if (const auto* observation = FindObservation(host, window);
                    observation != nullptr && !includedPanes.contains(observation->pane)) {
                    nativeWindows.push_back(observation);
                }
            }
            std::ranges::sort(nativeWindows, {}, &NativePaneObservation::dockOrder);
            for (const auto* observation : nativeWindows) {
                appendObservation(observation);
            }
            // During a native drag/drop commit the tab bar and node window list can lag the
            // window's factual DockNode pointer by one frame. Include those windows as the final
            // deterministic source instead of classifying the legal transition as invalid data.
            for (const auto& observation : host.framePanes) {
                if (observation.window != nullptr && observation.window->DockNode == nativeNode) {
                    appendObservation(&observation);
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
        return Result<DockSemanticNodeId>::Ok(semanticId);
    }

    [[nodiscard]] static auto NativeTreeMaterialized(const ImGuiDockNode* node) noexcept -> bool {
        if (node == nullptr) {
            return false;
        }
        if (!node->IsSplitNode()) {
            return true;
        }
        return (node->SplitAxis == ImGuiAxis_X || node->SplitAxis == ImGuiAxis_Y) &&
               NativeTreeMaterialized(node->ChildNodes[0]) &&
               NativeTreeMaterialized(node->ChildNodes[1]);
    }

    [[nodiscard]] auto ExtractTopology(NativeHostRecord& host, DockHostId hostId)
        -> Result<std::optional<DockTopologySnapshot>> {
        DockTopologySnapshot snapshot;
        snapshot.host = hostId;
        ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(host.nativeDockspace);
        const bool hasDockedPane = std::ranges::any_of(
            host.framePanes, [](const auto& pane) { return pane.result.docked; });
        if ((nativeRoot == nullptr && hasDockedPane) ||
            (nativeRoot != nullptr && !NativeTreeMaterialized(nativeRoot))) {
            return Result<std::optional<DockTopologySnapshot>>::Ok(std::nullopt);
        }

        const auto previousNativeToSemantic = host.nativeToSemantic;
        const auto previousSemanticToNative = host.semanticToNative;
        host.nativeToSemantic.clear();
        host.semanticToNative.clear();
        const auto restoreBindings = [&]() {
            host.nativeToSemantic = previousNativeToSemantic;
            host.semanticToNative = previousSemanticToNative;
        };
        if (nativeRoot != nullptr) {
            auto root = ExtractNode(host, previousNativeToSemantic, nativeRoot, true, snapshot);
            if (root.IsErr()) {
                restoreBindings();
                return Result<std::optional<DockTopologySnapshot>>::Err(
                    std::move(root).TakeError());
            }
            snapshot.root = root.Unwrap();
        }

        for (auto& observation : host.framePanes) {
            if (observation.result.docked && observation.nativeNode != 0) {
                const auto semantic = host.nativeToSemantic.find(observation.nativeNode);
                if (semantic == host.nativeToSemantic.end()) {
                    restoreBindings();
                    return Result<std::optional<DockTopologySnapshot>>::Ok(std::nullopt);
                }
                observation.resolvedNode = semantic->second;
            }
            std::optional<DockSemanticNodeId> semanticNode = observation.resolvedNode;
            if (observation.result.docked && !semanticNode.has_value() &&
                observation.preferredNode.has_value() &&
                FindSemanticNode(snapshot, *observation.preferredNode) != nullptr) {
                semanticNode = observation.preferredNode;
            }
            snapshot.panes.push_back(DockPaneTopology{
                .id = observation.pane,
                .semanticNode = semanticNode,
                .docked = observation.result.docked,
                .rawFloating = observation.result.rawFloating,
            });
        }

        auto validation = ValidateDockTopology(snapshot);
        if (validation.IsErr()) {
            restoreBindings();
            return Result<std::optional<DockTopologySnapshot>>::Err(
                std::move(validation)
                    .TakeError()
                    .WithContext("Captured DGUI native dock topology violated its contract"));
        }

        const bool rawFloating =
            std::ranges::any_of(snapshot.panes, [](const auto& pane) { return pane.rawFloating; });
        if (!rawFloating && !NativeDragInvolvesHost(host)) {
            auto canonical = CanonicalizeDockTopology(snapshot);
            if (canonical.IsErr()) {
                restoreBindings();
                return Result<std::optional<DockTopologySnapshot>>::Err(
                    std::move(canonical).TakeError().WithContext(
                        "Captured DGUI native dock topology could not be canonicalized"));
            }
            const bool structuralResidueRemoved =
                canonical.Unwrap().root != snapshot.root ||
                canonical.Unwrap().nodes.size() != snapshot.nodes.size();
            if (structuralResidueRemoved) {
                snapshot = std::move(canonical).Unwrap();
                PruneNativeBindings(host, snapshot);
                host.nativeRematerializationPending = true;
            }
        }
        return Result<std::optional<DockTopologySnapshot>>::Ok(std::move(snapshot));
    }
};

DockRuntime::DockRuntime() : impl_(std::make_unique<Impl>()) {}
DockRuntime::~DockRuntime() = default;
DockRuntime::DockRuntime(DockRuntime&&) noexcept = default;
auto DockRuntime::operator=(DockRuntime&&) noexcept -> DockRuntime& = default;

auto DockRuntime::BeginHost(const Context& context, const DockHostDesc& desc)
    -> Result<DockHostScope> {
    DUCT_TRY(ValidateHostDesc(desc));
    constexpr std::uint8_t kKnownCapabilities =
        static_cast<std::uint8_t>(DockHostCapability::UserSplit) |
        static_cast<std::uint8_t>(DockHostCapability::NativeTabExtraction);
    if ((static_cast<std::uint8_t>(desc.capabilities) &
         static_cast<std::uint8_t>(~kKnownCapabilities)) != 0U) {
        return Result<DockHostScope>::Err(ErrorCode::InvalidData,
                                          "DGUI dock host capabilities contain unknown flags",
                                          ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateNativeDockContext(context));
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->deferredCleanupError.has_value()) {
        Error failure = std::move(*impl_->deferredCleanupError);
        impl_->deferredCleanupError.reset();
        return Result<DockHostScope>::Err(std::move(failure));
    }
    if (impl_->activeHost.has_value()) {
        return Result<DockHostScope>::Err(ErrorCode::InvalidState, "DGUI dock hosts cannot overlap",
                                          ErrorSubsystem::Editor);
    }
    if (impl_->nativeContext != ImGui::GetCurrentContext()) {
        impl_->hosts.clear();
        impl_->nativeContext = ImGui::GetCurrentContext();
    }

    const ImGuiID nativeDockspace =
        ImGui::GetID(desc.stableId.data(), desc.stableId.data() + desc.stableId.size());
    if (nativeDockspace == 0) {
        return Result<DockHostScope>::Err(ErrorCode::InvalidData,
                                          "DGUI dock host native identity resolved to zero",
                                          ErrorSubsystem::Editor);
    }

    auto& record = impl_->hosts[desc.id];
    if (!record.stableId.empty() && record.stableId != desc.stableId) {
        return Result<DockHostScope>::Err(
            ErrorCode::InvalidData,
            "DGUI dock host stable identity changed for an existing typed host",
            ErrorSubsystem::Editor);
    }
    if (record.boundCapabilities.has_value() && *record.boundCapabilities != desc.capabilities) {
        return Result<DockHostScope>::Err(
            ErrorCode::InvalidData,
            "DGUI dock host capabilities changed for an existing typed host",
            ErrorSubsystem::Editor);
    }
    if (record.restoredLayoutPending &&
        (record.nativeDockspace != nativeDockspace || record.stableId != desc.stableId)) {
        return Result<DockHostScope>::Err(
            ErrorCode::InvalidData,
            "DGUI restored dock layout does not match the requested host identity",
            ErrorSubsystem::Editor);
    }
    record.stableId = desc.stableId;
    record.nativeDockspace = nativeDockspace;
    if (!record.boundCapabilities.has_value()) {
        record.boundCapabilities = desc.capabilities;
    }
    record.windowClass = ImGuiWindowClass{};
    record.windowClass.ClassId = nativeDockspace;
    record.windowClass.DockingAllowUnclassed = false;
    record.windowClass.DockNodeFlagsOverrideSet = NativeHostFlags(desc.capabilities);
    record.frameInput = desc.topology;
    if (!record.lastSnapshot.has_value()) {
        record.lastSnapshot = desc.topology;
    }
    record.tabFont = desc.tabFont;
    record.framePanes.clear();
    record.captureTopology = desc.captureTopology;
    record.nativeTopologyAppliedThisFrame = false;

    std::vector<std::pair<std::uint64_t, const detail::ScopedDockLayoutRestoreState*>>
        pendingRestores;
    for (const auto& [hostId, hostRecord] : impl_->hosts) {
        if (!hostRecord.restoredLayoutPending) {
            continue;
        }
        if (!hostRecord.restoredLayout.has_value()) {
            return Result<DockHostScope>::Err(ErrorCode::InvalidState,
                                              "DGUI restored dock layout state is unavailable",
                                              ErrorSubsystem::Editor);
        }
        pendingRestores.emplace_back(hostId.Value(), &*hostRecord.restoredLayout);
    }
    if (!pendingRestores.empty()) {
        std::ranges::sort(pendingRestores, [](const auto& left, const auto& right) {
            return left.first < right.first;
        });
        std::vector<const detail::ScopedDockLayoutRestoreState*> restoreStates;
        restoreStates.reserve(pendingRestores.size());
        for (const auto& pending : pendingRestores) {
            restoreStates.push_back(pending.second);
        }
        DUCT_TRY(detail::ApplyScopedDockLayouts(restoreStates));
        for (auto& [hostId, hostRecord] : impl_->hosts) {
            static_cast<void>(hostId);
            if (!hostRecord.restoredLayoutPending) {
                continue;
            }
            hostRecord.restoredLayout.reset();
            hostRecord.restoredLayoutPending = false;
            hostRecord.restoredTopologyAwaitingFirstBegin = true;
        }
    }
    if (record.restoredTopologyAwaitingFirstBegin) {
        record.appliedTopologyRevision = desc.topologyRevision;
        record.restoredTopologyAwaitingFirstBegin = false;
        // Native INI loading clears the whole ImGui docking context, so all staged scoped hosts
        // were restored in one batch above. Re-dock this host's panes from product topology on its
        // first submitted frame to bind restored nodes to the current extent and window class.
        record.nativeTopologyAppliedThisFrame = true;
    }

    auto nativeStyle = detail::PushNativeDockHostStyle(context, record.tabFont, desc.splitResize);
    if (nativeStyle.IsErr()) {
        return Result<DockHostScope>::Err(std::move(nativeStyle).TakeError());
    }
    const bool deferredRematerialization =
        record.nativeRematerializationPending && NativeWindowDragPayload() == nullptr;
    if (desc.initializeNativeTopology &&
        (record.appliedTopologyRevision != desc.topologyRevision || deferredRematerialization)) {
        auto applied = ApplyNativeTopology(record, desc);
        if (applied.IsErr()) {
            detail::PopNativeDockStyle(nativeStyle.Unwrap());
            return Result<DockHostScope>::Err(std::move(applied).TakeError());
        }
        record.nativeTopologyAppliedThisFrame = true;
        record.nativeRematerializationPending = false;
    }
    ImGui::DockBuilderSetNodeSize(nativeDockspace, ImVec2{desc.size.x, desc.size.y});
    ImGui::DockSpace(nativeDockspace, ImVec2{desc.size.x, desc.size.y},
                     NativeHostFlags(desc.capabilities), &record.windowClass);
    detail::PopNativeDockStyle(nativeStyle.Unwrap());
    NormalizeNativeLeafTabBars(ImGui::DockBuilderGetNode(nativeDockspace));

    auto semanticScope = context.RegisterSemanticScope(SemanticScopeKind::DockHost, false);
    if (semanticScope.IsErr()) {
        return Result<DockHostScope>::Err(std::move(semanticScope).TakeError());
    }

    impl_->activeHost = desc.id;
    impl_->activeContext = &context;
    impl_->activeHostFrameSerial = context.HostFrameSerial();
    impl_->activeHostScopeId = semanticScope.Unwrap();
    DockHostScope scope;
    scope.runtime_ = this;
    scope.host_ = desc.id;
    scope.hostFrameSerial_ = context.HostFrameSerial();
    scope.active_ = true;
    return Result<DockHostScope>::Ok(std::move(scope));
}

auto DockRuntime::BeginPane(const Context& context, const DockPaneDesc& desc)
    -> Result<DockPaneScope> {
    DUCT_TRY(ValidateNativeDockContext(context));
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != desc.host ||
        impl_->activeHostFrameSerial != context.HostFrameSerial()) {
        return Result<DockPaneScope>::Err(
            ErrorCode::InvalidState, "DGUI dock pane requires its active host in the same frame",
            ErrorSubsystem::Editor);
    }
    if (impl_->activePane.has_value()) {
        return Result<DockPaneScope>::Err(ErrorCode::InvalidState, "DGUI dock panes cannot overlap",
                                          ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid() || desc.title.empty() || desc.stableWindowId.empty() ||
        desc.stableWindowId.find("###") != std::string_view::npos ||
        !IsValidScrollOwner(desc.scrollOwner)) {
        return Result<DockPaneScope>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane requires identity, title, scroll ownership, valid compact-tab "
            "content, and a native-free stable window id",
            ErrorSubsystem::Editor);
    }
    auto& host = impl_->hosts.at(desc.host);
    if (FindObservation(host, desc.id) != nullptr) {
        return Result<DockPaneScope>::Err(ErrorCode::AlreadyExists,
                                          "DGUI dock pane was submitted twice in one frame",
                                          ErrorSubsystem::Editor);
    }
    const auto restoredPane = host.restoredPaneStableIds.find(desc.id);
    if (restoredPane != host.restoredPaneStableIds.end() &&
        restoredPane->second != desc.stableWindowId) {
        return Result<DockPaneScope>::Err(
            ErrorCode::InvalidData,
            "DGUI restored dock pane identity does not match the submitted pane",
            ErrorSubsystem::Editor);
    }
    const auto* inputPane = FindPaneTopology(host.frameInput, desc.id);
    if (inputPane != nullptr && desc.semanticNode.has_value() &&
        inputPane->semanticNode.has_value() && desc.semanticNode != inputPane->semanticNode) {
        return Result<DockPaneScope>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane preferred node disagrees with the host topology",
            ErrorSubsystem::Editor);
    }
    const auto preferredNode = desc.semanticNode.has_value() ? desc.semanticNode
                               : inputPane != nullptr        ? inputPane->semanticNode
                                                             : std::nullopt;
    if (preferredNode.has_value() && !IsSemanticLeaf(host.frameInput, *preferredNode)) {
        return Result<DockPaneScope>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane preferred semantic node must be an existing leaf",
            ErrorSubsystem::Editor);
    }

    NativePaneObservation observation;
    observation.pane = desc.id;
    observation.stableWindowId = std::string(desc.stableWindowId);
    observation.preferredNode = preferredNode;
    observation.scrollOwner = desc.scrollOwner;
    auto semanticScope = context.RegisterSemanticScope(SemanticScopeKind::DockPane, true);
    if (semanticScope.IsErr()) {
        return Result<DockPaneScope>::Err(std::move(semanticScope).TakeError());
    }
    if (desc.open == nullptr || *desc.open) {
        const std::string lookupName = BuildNativePaneName(desc);
        ImGuiWindow* existingWindow = ImGui::FindWindowByName(lookupName.c_str());
        const bool floatingChrome =
            existingWindow != nullptr &&
            !NativeNodeBelongsToHost(existingWindow->DockNode, host.nativeDockspace);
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
            floatingChrome ? detail::NativeDockPaneChromeMode::Floating
                           : detail::NativeDockPaneChromeMode::Docked);
        if (nativeStyle.IsErr()) {
            auto closed = context.CloseSemanticScope(semanticScope.Unwrap(),
                                                     SemanticScopeKind::DockPane, true);
            if (closed.IsErr()) {
                return Result<DockPaneScope>::Err(std::move(closed).TakeError());
            }
            return Result<DockPaneScope>::Err(std::move(nativeStyle).TakeError());
        }
        const std::string nativeName = BuildNativePaneName(
            desc, floatingChrome ? 0.0F : ImGui::GetStyle().FramePadding.x, true);
        ImGuiWindowFlags nativeFlags = ImGuiWindowFlags_NoCollapse;
        if (desc.scrollOwner == DockPaneScrollOwner::PaneContent) {
            nativeFlags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        }
        bool floatingOpen = true;
        bool* nativeOpen = desc.open;
        if (nativeOpen == nullptr && desc.floatingCloseButton && floatingChrome) {
            nativeOpen = &floatingOpen;
        }
        ImGui::SetNextWindowClass(&host.windowClass);
        if (desc.requestFocus) {
            ImGui::SetNextWindowFocus();
        }
        const bool beginVisible = ImGui::Begin(nativeName.c_str(), nativeOpen, nativeFlags);
        if (desc.scrollOwner == DockPaneScrollOwner::PaneContent) {
            ImGui::SetScrollX(0.0F);
            ImGui::SetScrollY(0.0F);
        }
        observation.beginVisible = beginVisible;
        observation.nativeEndRequired = true;
        observation.nativeStyle = nativeStyle.Unwrap();
        observation.nativeStylePushed = true;
        observation.window = ImGui::GetCurrentWindowRead();
        observation.result =
            CapturePaneResult(observation.window, desc.scrollOwner, host.nativeDockspace);
        observation.result.visible = beginVisible && observation.result.visible;
        if (!observation.result.visible) {
            observation.result.presentation = DockPanePresentationState::Hidden;
        }
        observation.result.closeRequested = nativeOpen != nullptr && !*nativeOpen;
        if (desc.iconRole.has_value()) {
            auto iconDraw =
                DrawNativeDockTabIcon(context, observation.window, *desc.iconRole, false);
            if (iconDraw.IsErr()) {
                ImGui::End();
                observation.nativeEndRequired = false;
                detail::PopNativeDockStyle(observation.nativeStyle);
                observation.nativeStylePushed = false;
                auto closed = context.CloseSemanticScope(semanticScope.Unwrap(),
                                                         SemanticScopeKind::DockPane, true);
                if (closed.IsErr()) {
                    return Result<DockPaneScope>::Err(std::move(closed).TakeError());
                }
                return Result<DockPaneScope>::Err(std::move(iconDraw).TakeError());
            }
        }
        observation.nativeNode =
            observation.window->DockNode != nullptr ? observation.window->DockNode->ID : 0;
        observation.dockOrder = observation.window->DockOrder;
    }

    host.framePanes.push_back(std::move(observation));
    impl_->activePane = desc.id;
    impl_->activePaneScopeId = semanticScope.Unwrap();
    DockPaneScope scope;
    scope.runtime_ = this;
    scope.pane_ = desc.id;
    scope.hostFrameSerial_ = context.HostFrameSerial();
    scope.result_ = host.framePanes.back().result;
    scope.active_ = true;
    return Result<DockPaneScope>::Ok(std::move(scope));
}

auto DockRuntime::SubmitTabWellAccessory(const Context& context,
                                         const DockTabWellAccessoryDesc& desc)
    -> Result<DockTabWellAccessoryResult> {
    DUCT_TRY(ValidateNativeDockContext(context));
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != desc.host ||
        impl_->activeHostFrameSerial != context.HostFrameSerial() ||
        impl_->activePane.has_value()) {
        return Result<DockTabWellAccessoryResult>::Err(
            ErrorCode::InvalidState,
            "DGUI dock tab-well accessory requires its active host after pane submission",
            ErrorSubsystem::Editor);
    }
    if (!desc.semanticNode.IsValid() || !desc.id.IsValid() || !std::isfinite(desc.width) ||
        !std::isfinite(desc.rightInset) || desc.width <= 0.0F || desc.rightInset < 0.0F) {
        return Result<DockTabWellAccessoryResult>::Err(
            ErrorCode::InvalidData,
            "DGUI dock tab-well accessory requires valid identity and finite geometry",
            ErrorSubsystem::Editor);
    }

    auto& host = impl_->hosts.at(desc.host);
    const auto nativeBinding = host.semanticToNative.find(desc.semanticNode);
    ImGuiDockNode* nativeNode = nativeBinding != host.semanticToNative.end()
                                    ? ImGui::DockBuilderGetNode(nativeBinding->second)
                                    : nullptr;
    if (nativeNode == nullptr || nativeNode->TabBar == nullptr ||
        nativeNode->TabBar->BarRect.GetWidth() <= 0.0F ||
        nativeNode->TabBar->BarRect.GetHeight() <= 0.0F) {
        return Result<DockTabWellAccessoryResult>::Ok({});
    }

    const ImGuiTabBar* tabBar = nativeNode->TabBar;
    float tabsEnd = tabBar->BarRect.Min.x;
    for (const ImGuiTabItem& tab : tabBar->Tabs) {
        tabsEnd = std::max(tabsEnd, tabBar->BarRect.Min.x + tab.Offset + tab.Width);
    }
    const float right = tabBar->BarRect.Max.x - desc.rightInset;
    const float left = right - desc.width;
    if (left <= tabsEnd + 2.0F || right <= left) {
        return Result<DockTabWellAccessoryResult>::Ok({
            .tabWellRect = NativeRect(tabBar->BarRect),
        });
    }

    const ImRect nativeRect{{left, tabBar->BarRect.Min.y}, {right, tabBar->BarRect.Max.y}};
    const Rect accessoryRect = NativeRect(nativeRect);
    auto recorded =
        context.RecordSemanticTarget(desc.id.value, SemanticTargetKind::HitTarget, accessoryRect);
    if (recorded.IsErr()) {
        return Result<DockTabWellAccessoryResult>::Err(std::move(recorded).TakeError());
    }
    return Result<DockTabWellAccessoryResult>::Ok({
        .tabWellRect = NativeRect(tabBar->BarRect),
        .accessoryRect = accessoryRect,
        .interaction = CaptureNativeRectInteraction(nativeRect, nativeNode, desc.disabled),
        .visible = true,
    });
}

auto DockRuntime::SubmitTabWellLeadingAccessory(const Context& context,
                                                const DockTabWellLeadingAccessoryDesc& desc)
    -> Result<DockTabWellLeadingAccessoryResult> {
    auto validContext = ValidateNativeDockContext(context);
    if (validContext.IsErr()) {
        return Result<DockTabWellLeadingAccessoryResult>::Err(std::move(validContext).TakeError());
    }
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != desc.host ||
        impl_->activeHostFrameSerial != context.HostFrameSerial() ||
        impl_->activePane.has_value()) {
        return Result<DockTabWellLeadingAccessoryResult>::Err(
            ErrorCode::InvalidState,
            "DGUI dock leading accessory requires its active host after pane submission",
            ErrorSubsystem::Editor);
    }
    if (!desc.semanticNode.IsValid() || !desc.id.IsValid() || !std::isfinite(desc.width) ||
        !std::isfinite(desc.iconSize) || desc.width <= 0.0F || desc.iconSize <= 0.0F ||
        desc.iconSize > desc.width) {
        return Result<DockTabWellLeadingAccessoryResult>::Err(
            ErrorCode::InvalidData,
            "DGUI dock leading accessory requires valid identity and finite geometry",
            ErrorSubsystem::Editor);
    }
    const ui_runtime::UiDrawContext* ui = detail::ContextAccess::DrawContext(context);
    if (ui == nullptr || ui->icons == nullptr || ui->theme == nullptr ||
        ui->theme->Current() == nullptr) {
        return Result<DockTabWellLeadingAccessoryResult>::Err(
            ErrorCode::InvalidData, "DGUI dock leading accessory requires resolved UI resources",
            ErrorSubsystem::Editor);
    }

    auto& host = impl_->hosts.at(desc.host);
    const auto nativeBinding = host.semanticToNative.find(desc.semanticNode);
    ImGuiDockNode* nativeNode = nativeBinding != host.semanticToNative.end()
                                    ? ImGui::DockBuilderGetNode(nativeBinding->second)
                                    : nullptr;
    if (nativeNode == nullptr || nativeNode->TabBar == nullptr ||
        nativeNode->TabBar->Tabs.Size < 2 || nativeNode->TabBar->BarRect.GetWidth() <= 0.0F ||
        nativeNode->TabBar->BarRect.GetHeight() <= 0.0F ||
        !ImGui::DockNodeBeginAmendTabBar(nativeNode)) {
        return Result<DockTabWellLeadingAccessoryResult>::Ok({});
    }

    const float accessoryVerticalPadding =
        std::max(0.0F, (nativeNode->TabBar->BarRect.GetHeight() - ImGui::GetFontSize()) * 0.5F);
    auto accessoryStyle =
        detail::PushNativeDockLeadingAccessoryStyle(context, accessoryVerticalPadding);
    if (accessoryStyle.IsErr()) {
        ImGui::DockNodeEndAmendTabBar();
        return Result<DockTabWellLeadingAccessoryResult>::Err(
            std::move(accessoryStyle).TakeError());
    }
    const std::string nativeId = "##" + std::string(desc.id.value);
    ImGui::SetNextItemWidth(desc.width);
    if (desc.disabled) {
        ImGui::BeginDisabled();
    }
    static_cast<void>(ImGui::TabItemButton(nativeId.c_str(), ImGuiTabItemFlags_Leading |
                                                                 ImGuiTabItemFlags_NoTooltip));
    const InteractionResult interaction =
        detail::CaptureActivatedNativeInteraction(false, desc.disabled);
    const ImRect nativeItemRect{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    if (desc.disabled) {
        ImGui::EndDisabled();
    }
    detail::PopNativeStyle(accessoryStyle.Unwrap());
    ImGui::DockNodeEndAmendTabBar();

    auto icon = ui->icons->Icon(desc.icon, ui->scale.fontRasterScale);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    "DGUI dock leading accessory icon unavailable");
    }
    const auto& theme = *ui->theme->Current();
    ImDrawList* drawList = nativeNode->TabBar->Window != nullptr
                               ? nativeNode->TabBar->Window->DrawList
                               : nativeNode->HostWindow->DrawList;
    const auto themeColor = [&](ui_theme::ColorRole role) {
        const auto& color = theme.colors[static_cast<std::size_t>(role)];
        return ImGui::ColorConvertFloat4ToU32(ImVec4{color.x, color.y, color.z, color.w});
    };
    const ImRect nativeAccessoryRect{
        {nativeItemRect.Min.x, nativeNode->TabBar->BarRect.Min.y},
        {nativeItemRect.Max.x, nativeNode->TabBar->BarRect.Max.y},
    };
    ImRect nativeSurfaceRect = nativeAccessoryRect;
    nativeSurfaceRect.Min.y += GImGui->CurrentDpiScale;
    const float rounding = std::max(0.0F, 3.0F * ui->scale.userScale);
    const auto surfaceRole = interaction.active    ? ui_theme::ColorRole::Accent
                             : interaction.hovered ? ui_theme::ColorRole::SurfaceRaisedHover
                                                   : ui_theme::ColorRole::SurfaceRaised;
    drawList->AddRectFilled(nativeSurfaceRect.Min, nativeSurfaceRect.Max, themeColor(surfaceRole),
                            rounding, ImDrawFlags_RoundCornersTop);

    const float iconSize = std::min(desc.iconSize, std::max(0.0F, nativeAccessoryRect.GetHeight() -
                                                                      4.0F * ui->scale.userScale));
    const ImVec2 iconMin{nativeAccessoryRect.GetCenter().x - iconSize * 0.5F,
                         nativeAccessoryRect.GetCenter().y - iconSize * 0.5F};
    const auto& iconDesc = icon.Unwrap();
    drawList->AddImage(static_cast<ImTextureID>(iconDesc.texture.Pack()), iconMin,
                       {iconMin.x + iconSize, iconMin.y + iconSize},
                       {iconDesc.uv.u0, iconDesc.uv.v0}, {iconDesc.uv.u1, iconDesc.uv.v1},
                       IM_COL32_WHITE);

    const Rect accessoryRect = NativeRect(nativeAccessoryRect);
    auto recorded =
        context.RecordSemanticTarget(desc.id.value, SemanticTargetKind::HitTarget, accessoryRect);
    if (recorded.IsErr()) {
        return Result<DockTabWellLeadingAccessoryResult>::Err(std::move(recorded).TakeError());
    }
    return Result<DockTabWellLeadingAccessoryResult>::Ok({
        .tabWellRect = NativeRect(nativeNode->TabBar->BarRect),
        .accessoryRect = accessoryRect,
        .interaction = interaction,
        .visible = true,
    });
}

auto DockRuntime::EndPane(DockPaneId pane, std::uint64_t hostFrameSerial)
    -> Result<DockPaneResult> {
    if (!impl_ || !impl_->activeHost.has_value() || !impl_->activePane.has_value() ||
        *impl_->activePane != pane || impl_->activeHostFrameSerial != hostFrameSerial) {
        return Result<DockPaneResult>::Err(
            ErrorCode::InvalidState, "DGUI dock pane scope does not match the active runtime scope",
            ErrorSubsystem::Editor);
    }

    auto& host = impl_->hosts.at(*impl_->activeHost);
    auto* observation = FindObservation(host, pane);
    if (observation == nullptr) {
        return Result<DockPaneResult>::Err(ErrorCode::InvalidState,
                                           "Active DGUI dock pane record is missing",
                                           ErrorSubsystem::Editor);
    }

    Result<DockPaneResult> result = Result<DockPaneResult>::Ok(observation->result);
    if (observation->nativeEndRequired) {
        const bool closeRequested = observation->result.closeRequested;
        auto captured = CapturePaneResult(ImGui::GetCurrentWindowRead(), observation->scrollOwner,
                                          host.nativeDockspace);
        ImGui::End();
        observation->nativeEndRequired = false;
        if (observation->nativeStylePushed) {
            detail::PopNativeDockStyle(observation->nativeStyle);
            observation->nativeStylePushed = false;
        }
        observation->result = captured;
        observation->result.visible = observation->beginVisible && observation->result.visible;
        if (!observation->result.visible) {
            observation->result.presentation = DockPanePresentationState::Hidden;
        }
        observation->result.closeRequested = closeRequested;
        observation->nativeNode =
            observation->window->DockNode != nullptr ? observation->window->DockNode->ID : 0;
        observation->dockOrder = observation->window->DockOrder;
        result = Result<DockPaneResult>::Ok(observation->result);
    }
    auto closed = impl_->activeContext->CloseSemanticScope(impl_->activePaneScopeId,
                                                           SemanticScopeKind::DockPane, true);
    impl_->activePane.reset();
    impl_->activePaneScopeId = 0;
    if (closed.IsErr()) {
        return Result<DockPaneResult>::Err(std::move(closed).TakeError());
    }
    return result;
}

void DockRuntime::AbortPane(DockPaneId pane, std::uint64_t hostFrameSerial) noexcept {
    if (!impl_ || !impl_->activeHost.has_value() || !impl_->activePane.has_value() ||
        *impl_->activePane != pane || impl_->activeHostFrameSerial != hostFrameSerial) {
        if (impl_) {
            impl_->RecordCleanupFailure(
                Result<void>::Err(ErrorCode::InvalidState,
                                  "DGUI dock pane rollback does not match the active runtime scope",
                                  ErrorSubsystem::Editor));
        }
        return;
    }

    const auto hostRecord = impl_->hosts.find(*impl_->activeHost);
    NativePaneObservation* observation =
        hostRecord != impl_->hosts.end() ? FindObservation(hostRecord->second, pane) : nullptr;
    if (observation != nullptr && ImGui::GetCurrentContext() != nullptr) {
        if (observation->nativeEndRequired) {
            ImGui::End();
            observation->nativeEndRequired = false;
        }
        if (observation->nativeStylePushed) {
            detail::PopNativeDockStyle(observation->nativeStyle);
            observation->nativeStylePushed = false;
        }
    }
    if (impl_->activeContext != nullptr) {
        impl_->RecordCleanupFailure(impl_->activeContext->CloseSemanticScope(
            impl_->activePaneScopeId, SemanticScopeKind::DockPane, true));
    }
    impl_->activePane.reset();
    impl_->activePaneScopeId = 0;
}

auto DockRuntime::EndHost(DockHostId host, std::uint64_t hostFrameSerial) -> Result<void> {
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != host ||
        impl_->activeHostFrameSerial != hostFrameSerial || impl_->activePane.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI dock host scope does not match the active runtime scope",
                                 ErrorSubsystem::Editor);
    }

    auto& record = impl_->hosts.at(host);
    const auto closeSemanticHost = [this]() {
        return impl_->activeContext->CloseSemanticScope(impl_->activeHostScopeId,
                                                        SemanticScopeKind::DockHost, false);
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
    UpdateNativeDragIdentity(record);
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

    if (!extracted.Unwrap().has_value()) {
        return Result<void>::Ok();
    }
    auto stableTopology = std::move(*extracted.Unwrap());
    if (NativeWindowDragPayload() == nullptr) {
        record.nativeDragIdentity.reset();
    }

    const auto& previous =
        record.lastSnapshot.has_value() ? *record.lastSnapshot : record.frameInput;
    auto events = DiffDockTopology(previous, stableTopology);
    if (events.IsErr()) {
        return Result<void>::Err(std::move(events).TakeError());
    }
    record.pendingEvents.insert(record.pendingEvents.end(), events.Unwrap().begin(),
                                events.Unwrap().end());
    record.lastSnapshot = std::move(stableTopology);
    return Result<void>::Ok();
}

void DockRuntime::AbortHost(DockHostId host, std::uint64_t hostFrameSerial) noexcept {
    if (!impl_ || !impl_->activeHost.has_value() || *impl_->activeHost != host ||
        impl_->activeHostFrameSerial != hostFrameSerial) {
        if (impl_) {
            impl_->RecordCleanupFailure(
                Result<void>::Err(ErrorCode::InvalidState,
                                  "DGUI dock host rollback does not match the active runtime scope",
                                  ErrorSubsystem::Editor));
        }
        return;
    }
    if (impl_->activePane.has_value()) {
        AbortPane(*impl_->activePane, hostFrameSerial);
    }
    if (impl_->activeContext != nullptr) {
        impl_->RecordCleanupFailure(impl_->activeContext->CloseSemanticScope(
            impl_->activeHostScopeId, SemanticScopeKind::DockHost, false));
    }
    impl_->activeHost.reset();
    impl_->activeContext = nullptr;
    impl_->activeHostFrameSerial = 0;
    impl_->activeHostScopeId = 0;
}

auto DockRuntime::Topology(DockHostId host) const -> Result<DockTopologySnapshot> {
    if (!impl_ || !host.IsValid()) {
        return Result<DockTopologySnapshot>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock topology query requires a valid host",
                                                 ErrorSubsystem::Editor);
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() || !found->second.lastSnapshot.has_value()) {
        return Result<DockTopologySnapshot>::Err(
            ErrorCode::InvalidState, "DGUI dock host has no completed topology snapshot",
            ErrorSubsystem::Editor);
    }
    return Result<DockTopologySnapshot>::Ok(*found->second.lastSnapshot);
}

auto DockRuntime::ConsumeTopologyEvents(DockHostId host) -> Result<std::vector<DockTopologyEvent>> {
    if (!impl_ || !host.IsValid()) {
        return Result<std::vector<DockTopologyEvent>>::Err(
            ErrorCode::InvalidData, "DGUI dock event query requires a valid host",
            ErrorSubsystem::Editor);
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end()) {
        return Result<std::vector<DockTopologyEvent>>::Err(
            ErrorCode::InvalidState, "DGUI dock event host does not exist", ErrorSubsystem::Editor);
    }
    auto events = std::move(found->second.pendingEvents);
    found->second.pendingEvents.clear();
    return Result<std::vector<DockTopologyEvent>>::Ok(std::move(events));
}

auto DockRuntime::CaptureLayout(DockHostId host) const -> Result<ScopedDockLayoutBlob> {
    if (!impl_ || !host.IsValid() || impl_->activeHost.has_value() ||
        impl_->activePane.has_value()) {
        return Result<ScopedDockLayoutBlob>::Err(
            ErrorCode::InvalidState,
            "DGUI scoped dock capture requires an idle runtime and valid host",
            ErrorSubsystem::Editor);
    }
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() || found->second.stableId.empty() ||
        found->second.nativeDockspace == 0 || !found->second.lastSnapshot.has_value()) {
        return Result<ScopedDockLayoutBlob>::Err(
            ErrorCode::InvalidState, "DGUI scoped dock capture requires a completed host frame",
            ErrorSubsystem::Editor);
    }
    const auto& record = found->second;
    std::vector<detail::ScopedDockNativeNodeBinding> nodes;
    nodes.reserve(record.nativeToSemantic.size());
    for (const auto& [nativeNode, semanticNode] : record.nativeToSemantic) {
        nodes.push_back({.nativeNode = nativeNode, .semanticNode = semanticNode});
    }
    std::ranges::sort(nodes, {}, &detail::ScopedDockNativeNodeBinding::nativeNode);

    std::vector<detail::ScopedDockNativePaneBinding> panes;
    panes.reserve(record.framePanes.size());
    for (const auto& pane : record.framePanes) {
        panes.push_back({.pane = pane.pane, .stableWindowId = pane.stableWindowId});
    }
    std::ranges::sort(panes, [](const auto& left, const auto& right) {
        return left.pane.Value() < right.pane.Value();
    });
    return detail::CaptureScopedDockLayout({.hostStableId = record.stableId,
                                            .nativeRoot = record.nativeDockspace,
                                            .nodes = nodes,
                                            .panes = panes});
}

auto DockRuntime::RestoreLayout(DockHostId host, const ScopedDockLayoutBlob& blob) -> Result<void> {
    if (!host.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI scoped dock restore requires a valid host",
                                 ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr ||
        (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "DGUI scoped dock restore requires an active native docking context",
            ErrorSubsystem::Editor);
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->activeHost.has_value() || impl_->activePane.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI scoped dock restore requires an idle runtime",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->nativeContext != ImGui::GetCurrentContext()) {
        impl_->hosts.clear();
        impl_->nativeContext = ImGui::GetCurrentContext();
    }
    if (impl_->hosts.contains(host)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "DGUI scoped dock host is already initialized",
                                 ErrorSubsystem::Editor);
    }
    const bool materializedHost = std::ranges::any_of(impl_->hosts, [](const auto& entry) {
        const auto& record = entry.second;
        return !record.restoredLayoutPending && !record.restoredTopologyAwaitingFirstBegin;
    });
    if (materializedHost) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "DGUI scoped dock restores must be staged before any host is materialized",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto state, detail::RestoreScopedDockLayout(blob));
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

auto DockRuntime::Reset() -> Result<void> {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
        return Result<void>::Ok();
    }
    if (impl_->activeHost.has_value() || impl_->activePane.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI dock runtime cannot reset with active scopes",
                                 ErrorSubsystem::Editor);
    }
    impl_ = std::make_unique<Impl>();
    return Result<void>::Ok();
}

} // namespace duct::dgui
