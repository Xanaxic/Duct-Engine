#include "editor_workspace_persistence.h"

#include "editor_workspace_host_reducer.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/atomic_file.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr std::string_view kMagic = "DUCT_EDITOR_WORKSPACE_LAYOUT";
constexpr std::size_t kMaximumRecordCount = 65'536;
constexpr std::uintmax_t kMaximumFileBytes = 64U * 1024U * 1024U;

template <typename T>
[[nodiscard]] auto PersistenceError(ErrorCode code, std::string message) -> Result<T> {
    return Result<T>::Err(code, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto StableIdValid(std::string_view stableId) noexcept -> bool {
    return !stableId.empty() && stableId.find('\0') == std::string_view::npos;
}

[[nodiscard]] auto WindowHostKindValid(EditorWindowHostKind kind) noexcept -> bool {
    return kind >= EditorWindowHostKind::PrimaryEditor && kind <= EditorWindowHostKind::Tool;
}

[[nodiscard]] auto WorkspaceKindValid(EditorWorkspaceKind kind) noexcept -> bool {
    return kind >= EditorWorkspaceKind::Scene && kind <= EditorWorkspaceKind::Profiler;
}

[[nodiscard]] auto PaneKindValid(EditorPaneKind kind) noexcept -> bool {
    return kind >= EditorPaneKind::Toolbox && kind <= EditorPaneKind::FrameInspector;
}

[[nodiscard]] auto SplitDirectionValid(EditorDockSplitDirection direction) noexcept -> bool {
    return direction >= EditorDockSplitDirection::None &&
           direction <= EditorDockSplitDirection::Vertical;
}

[[nodiscard]] auto PlacementRelativeValid(EditorDockPlacementRelative placement) noexcept -> bool {
    return placement >= EditorDockPlacementRelative::Tab &&
           placement <= EditorDockPlacementRelative::After;
}

[[nodiscard]] auto DocumentTypeValid(editor_framework::EditorDocumentType type) noexcept -> bool {
    return type >= editor_framework::EditorDocumentType::Scene &&
           type <= editor_framework::EditorDocumentType::Timeline;
}

[[nodiscard]] auto PersistedPlacementValid(const EditorPersistedWindowPlacement& placement) noexcept
    -> bool {
    return placement.logicalPlacement.width > 0 && placement.logicalPlacement.height > 0 &&
           placement.sourceUsableBounds.width > 0 && placement.sourceUsableBounds.height > 0 &&
           std::isfinite(placement.sourceDpiScale) && placement.sourceDpiScale > 0.0F;
}

[[nodiscard]] auto PaneRuntimeState(const EditorWorkspaceLayoutDocumentV1& document)
    -> EditorPaneRuntimeState {
    EditorPaneRuntimeState state;
    state.panes.reserve(document.panes.size());
    for (const auto& pane : document.panes) {
        state.panes.push_back(pane.state);
    }
    return state;
}

struct ProductLookup {
    std::unordered_map<EditorWindowHostId, const EditorWindowHostRecord*> hosts;
    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceRecord*> workspaces;
    std::unordered_map<EditorWorkspaceInstanceId, EditorWorkspaceHostId> workspaceOwners;
    std::unordered_map<dgui::DguiDockHostId, std::string_view> dockStableIds;
};

[[nodiscard]] auto BuildProductLookup(const EditorWorkspaceLayoutDocumentV1& document)
    -> ProductLookup {
    ProductLookup lookup;
    for (const auto& host : document.hosts) {
        lookup.hosts.emplace(host.id, &host);
        if (host.dockHost.has_value()) {
            lookup.dockStableIds.emplace(*host.dockHost, host.dockHostStableId);
        }
    }
    for (const auto& workspace : document.workspaces) {
        lookup.workspaces.emplace(workspace.id, &workspace);
        lookup.dockStableIds.emplace(workspace.dockHost, workspace.dockHostStableId);
    }
    for (const auto& host : document.workspaceRuntime.hosts) {
        for (const auto workspace : host.orderedTabs) {
            lookup.workspaceOwners.emplace(workspace, host.id);
        }
    }
    return lookup;
}

[[nodiscard]] auto ExpectedDockHosts(const EditorWorkspaceLayoutDocumentV1& document)
    -> std::vector<dgui::DguiDockHostId> {
    std::vector<dgui::DguiDockHostId> result;
    result.reserve(document.workspaces.size() + document.hosts.size());
    for (const auto& workspace : document.workspaces) {
        result.push_back(workspace.dockHost);
    }
    for (const auto& host : document.hosts) {
        if (host.kind == EditorWindowHostKind::Tool && host.dockHost.has_value()) {
            result.push_back(*host.dockHost);
        }
    }
    std::ranges::sort(result, {}, &dgui::DguiDockHostId::Value);
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

[[nodiscard]] auto RectangleIntersectionArea(const platform::WindowPlacement& placement,
                                             const platform::DesktopLogicalRect& area) noexcept
    -> std::uint64_t {
    const auto left = std::max<std::int64_t>(placement.x, area.x);
    const auto top = std::max<std::int64_t>(placement.y, area.y);
    const auto right =
        std::min<std::int64_t>(static_cast<std::int64_t>(placement.x) + placement.width,
                               static_cast<std::int64_t>(area.x) + area.width);
    const auto bottom =
        std::min<std::int64_t>(static_cast<std::int64_t>(placement.y) + placement.height,
                               static_cast<std::int64_t>(area.y) + area.height);
    if (right <= left || bottom <= top) {
        return 0;
    }
    return static_cast<std::uint64_t>(right - left) * static_cast<std::uint64_t>(bottom - top);
}

[[nodiscard]] auto ClampCoordinate(std::int32_t value, std::int32_t origin,
                                   std::uint32_t areaExtent, std::uint32_t windowExtent) noexcept
    -> std::int32_t {
    const auto upper = static_cast<std::int64_t>(origin) + areaExtent - windowExtent;
    return static_cast<std::int32_t>(
        std::clamp<std::int64_t>(value, origin, std::max<std::int64_t>(origin, upper)));
}

} // namespace

auto ValidateEditorWorkspaceLayoutDocument(const EditorWorkspaceLayoutDocumentV1& document)
    -> Result<void> {
    if (document.schemaVersion != EditorWorkspaceLayoutDocumentV1::kSchemaVersion) {
        return PersistenceError<void>(ErrorCode::SchemaVersionMismatch,
                                      "Editor workspace layout schema is unsupported");
    }
    if (document.hosts.empty() || document.workspaces.empty() || document.panes.empty()) {
        return PersistenceError<void>(
            ErrorCode::InvalidData,
            "Editor workspace layout requires window hosts, workspaces, and panes");
    }

    std::unordered_map<EditorWindowHostId, const EditorWindowHostRecord*> hosts;
    std::unordered_set<std::string> hostStableIds;
    std::unordered_set<dgui::DguiDockHostId> toolDockHosts;
    std::unordered_set<std::string> dockStableIds;
    std::size_t primaryHostCount = 0;
    for (const auto& host : document.hosts) {
        const bool tool = host.kind == EditorWindowHostKind::Tool;
        if (!host.id.IsValid() || !WindowHostKindValid(host.kind) ||
            !StableIdValid(host.stableId) || !hosts.emplace(host.id, &host).second ||
            !hostStableIds.insert(host.stableId).second ||
            (host.placement.has_value() && !PersistedPlacementValid(*host.placement)) ||
            tool != host.dockHost.has_value() || tool != !host.dockHostStableId.empty()) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace layout has invalid or duplicated window host records");
        }
        if (tool && (!host.dockHost->IsValid() || !toolDockHosts.insert(*host.dockHost).second ||
                     !StableIdValid(host.dockHostStableId) ||
                     !dockStableIds.insert(host.dockHostStableId).second)) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace layout has invalid or duplicated tool dock hosts");
        }
        primaryHostCount += host.kind == EditorWindowHostKind::PrimaryEditor ? 1U : 0U;
    }
    if (primaryHostCount != 1) {
        return PersistenceError<void>(ErrorCode::InvalidData,
                                      "Editor workspace layout requires exactly one primary host");
    }

    auto workspaceStateValid = ValidateEditorWorkspaceRuntimeState(document.workspaceRuntime);
    if (workspaceStateValid.IsErr()) {
        return Result<void>::Err(std::move(workspaceStateValid).TakeError());
    }

    std::unordered_map<EditorWorkspaceInstanceId, EditorWorkspaceHostId> workspaceOwners;
    std::unordered_set<EditorWindowHostId> usedWorkspaceWindowHosts;
    for (const auto& workspaceHost : document.workspaceRuntime.hosts) {
        const auto host = hosts.find(workspaceHost.windowHost);
        if (host == hosts.end() ||
            (workspaceHost.primary && host->second->kind != EditorWindowHostKind::PrimaryEditor) ||
            (!workspaceHost.primary && host->second->kind != EditorWindowHostKind::Workspace) ||
            !usedWorkspaceWindowHosts.insert(workspaceHost.windowHost).second) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace host state does not match its window host record");
        }
        for (const auto workspace : workspaceHost.orderedTabs) {
            workspaceOwners.emplace(workspace, workspaceHost.id);
        }
    }
    for (const auto& host : document.hosts) {
        if (host.kind != EditorWindowHostKind::Tool &&
            !usedWorkspaceWindowHosts.contains(host.id)) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace layout contains an unowned workspace window host");
        }
    }

    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceRecord*> workspaces;
    std::unordered_set<std::string> workspaceStableIds;
    std::unordered_set<dgui::DguiDockHostId> workspaceDockHosts;
    std::unordered_set<EditorWorkspaceKind> workspaceKinds;
    for (const auto& workspace : document.workspaces) {
        if (!workspace.id.IsValid() || !WorkspaceKindValid(workspace.kind) ||
            !StableIdValid(workspace.stableId) || !workspace.dockHost.IsValid() ||
            !StableIdValid(workspace.dockHostStableId) || !StableIdValid(workspace.presetId) ||
            !workspaces.emplace(workspace.id, &workspace).second ||
            !workspaceStableIds.insert(workspace.stableId).second ||
            !workspaceDockHosts.insert(workspace.dockHost).second ||
            toolDockHosts.contains(workspace.dockHost) ||
            !dockStableIds.insert(workspace.dockHostStableId).second ||
            !workspaceKinds.insert(workspace.kind).second ||
            !workspaceOwners.contains(workspace.id)) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace layout has invalid or duplicated workspace records");
        }
        if (workspace.documentBinding.has_value()) {
            auto validDocument = workspace.documentBinding->Validate();
            if (validDocument.IsErr() || !workspace.documentBinding->IsPersistent() ||
                !DocumentTypeValid(workspace.documentBinding->type)) {
                return PersistenceError<void>(ErrorCode::InvalidData,
                                              "Editor workspace layout cannot persist an invalid "
                                              "or transient document binding");
            }
        }
    }
    if (workspaces.size() != workspaceOwners.size()) {
        return PersistenceError<void>(
            ErrorCode::InvalidData,
            "Editor workspace layout records do not exactly cover ordered workspace tabs");
    }

    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<std::string> paneStableIds;
    std::unordered_set<EditorWindowHostId> usedToolWindowHosts;
    std::unordered_map<dgui::DguiDockHostId, EditorWindowHostId> toolDockOwners;
    for (const auto& pane : document.panes) {
        const auto workspace = workspaces.find(pane.state.workspace);
        const bool hasWindowHost =
            pane.state.windowHost.has_value() && pane.state.windowHost->IsValid();
        const bool hasDockHost = pane.state.dockHost.has_value() && pane.state.dockHost->IsValid();
        if (!StableIdValid(pane.stableId) || !PaneKindValid(pane.state.kind) ||
            !WorkspaceKindValid(pane.state.workspaceKind) || !pane.state.id.IsValid() ||
            !pane.state.workspace.IsValid() || !pane.state.dockPane.IsValid() ||
            !paneIds.insert(pane.state.id).second || !paneStableIds.insert(pane.stableId).second ||
            workspace == workspaces.end() || workspace->second->kind != pane.state.workspaceKind ||
            hasWindowHost != hasDockHost || pane.state.open != hasWindowHost ||
            (pane.state.returnAnchor.has_value() &&
             (!SplitDirectionValid(pane.state.returnAnchor->splitDirection) ||
              !PlacementRelativeValid(pane.state.returnAnchor->placement) ||
              !workspaces.contains(pane.state.returnAnchor->workspace)))) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Editor workspace layout has invalid or duplicated pane records");
        }
        if (!pane.state.open) {
            continue;
        }
        const auto host = hosts.find(*pane.state.windowHost);
        if (host == hosts.end()) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Open editor pane references an unknown window host");
        }
        if (host->second->kind == EditorWindowHostKind::Tool) {
            if (*host->second->dockHost != *pane.state.dockHost) {
                return PersistenceError<void>(
                    ErrorCode::InvalidData,
                    "Tool-hosted editor pane does not match its tool dock host");
            }
            usedToolWindowHosts.insert(host->second->id);
            const auto [owner, inserted] =
                toolDockOwners.emplace(*pane.state.dockHost, host->second->id);
            if (!inserted && owner->second != host->second->id) {
                return PersistenceError<void>(ErrorCode::InvalidData,
                                              "Tool dock host has multiple window owners");
            }
            continue;
        }
        const auto owner = workspaceOwners.find(pane.state.workspace);
        const auto workspaceHost =
            owner != workspaceOwners.end()
                ? std::ranges::find(document.workspaceRuntime.hosts, owner->second,
                                    &EditorWorkspaceHostState::id)
                : document.workspaceRuntime.hosts.end();
        if (workspaceHost == document.workspaceRuntime.hosts.end() ||
            workspaceHost->windowHost != *pane.state.windowHost ||
            workspace->second->dockHost != *pane.state.dockHost) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Workspace pane ownership does not match the active workspace host");
        }
    }
    for (const auto& host : document.hosts) {
        if (host.kind == EditorWindowHostKind::Tool && !usedToolWindowHosts.contains(host.id)) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Editor workspace layout contains an empty tool host");
        }
    }

    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    if (catalog.IsErr()) {
        return Result<void>::Err(std::move(catalog).TakeError());
    }
    auto paneRuntime =
        EditorPaneRuntime::Create(std::move(catalog).Unwrap(), PaneRuntimeState(document));
    if (paneRuntime.IsErr()) {
        return Result<void>::Err(std::move(paneRuntime).TakeError());
    }

    if (document.activeWorkspace.has_value()) {
        const auto active = workspaces.find(*document.activeWorkspace);
        bool activeInHost = false;
        for (const auto& host : document.workspaceRuntime.hosts) {
            activeInHost = activeInHost || host.activeTab == document.activeWorkspace;
        }
        if (active == workspaces.end() || !activeInHost) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Last active workspace is not an active tab in any workspace host");
        }
    }
    if (document.activePane.has_value()) {
        const auto active = std::ranges::find_if(document.panes, [&](const auto& pane) {
            return pane.state.id == *document.activePane;
        });
        if (active == document.panes.end() || !active->state.open) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Last active pane is missing or closed");
        }
    }
    return Result<void>::Ok();
}

auto CaptureEditorWorkspaceLayout(EditorWorkspaceLayoutDocumentV1 product,
                                  std::span<const EditorDockHostCaptureSource> dockHosts)
    -> Result<EditorWorkspaceLayoutBundle> {
    auto productValid = ValidateEditorWorkspaceLayoutDocument(product);
    if (productValid.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(productValid).TakeError());
    }
    const auto expected = ExpectedDockHosts(product);
    if (dockHosts.size() != expected.size()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData,
            "Editor workspace capture sources do not exactly cover live dock hosts");
    }
    std::unordered_set<dgui::DguiDockHostId> captured;
    EditorWorkspaceLayoutBundle bundle{.product = std::move(product)};
    bundle.dockHosts.reserve(dockHosts.size());
    for (const auto& source : dockHosts) {
        if (!source.dockHost.IsValid() || source.runtime == nullptr ||
            !std::ranges::binary_search(expected, source.dockHost) ||
            !captured.insert(source.dockHost).second) {
            return PersistenceError<EditorWorkspaceLayoutBundle>(
                ErrorCode::InvalidData,
                "Editor workspace capture source is invalid, duplicated, or unexpected");
        }
        auto blob = source.runtime->CaptureLayout(source.dockHost);
        if (blob.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(blob).TakeError());
        }
        bundle.dockHosts.push_back({.dockHost = source.dockHost, .blob = std::move(blob).Unwrap()});
    }
    std::ranges::sort(bundle.dockHosts, {}, [](const auto& item) { return item.dockHost.Value(); });
    return Result<EditorWorkspaceLayoutBundle>::Ok(std::move(bundle));
}

auto PrepareEditorWorkspaceLayoutRestore(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<EditorWorkspaceLayoutRestorePlan> {
    auto productValid = ValidateEditorWorkspaceLayoutDocument(bundle.product);
    if (productValid.IsErr()) {
        return Result<EditorWorkspaceLayoutRestorePlan>::Err(std::move(productValid).TakeError());
    }
    const auto lookup = BuildProductLookup(bundle.product);
    const auto expected = ExpectedDockHosts(bundle.product);
    std::unordered_map<dgui::DguiDockHostId, std::vector<const EditorDockHostLayoutRecord*>> blobs;
    for (const auto& record : bundle.dockHosts) {
        blobs[record.dockHost].push_back(&record);
    }

    EditorWorkspaceLayoutRestorePlan plan{.product = bundle.product};
    plan.dockHosts.reserve(expected.size());
    for (const auto dockHost : expected) {
        EditorDockHostRestoreDecision decision{.dockHost = dockHost};
        const auto records = blobs.find(dockHost);
        const auto expectedStableId = lookup.dockStableIds.find(dockHost);
        if (records == blobs.end()) {
            decision.diagnostic =
                "Missing native dock layout; deterministic preset required for host " +
                std::to_string(dockHost.Value());
        } else if (records->second.size() != 1) {
            decision.diagnostic =
                "Duplicated native dock layout; deterministic preset required for host " +
                std::to_string(dockHost.Value());
        } else if (expectedStableId == lookup.dockStableIds.end() ||
                   records->second.front()->blob.hostStableId != expectedStableId->second) {
            decision.diagnostic =
                "Native dock layout identity mismatch; deterministic preset required for host " +
                std::to_string(dockHost.Value());
        } else {
            auto valid = dgui::ValidateDguiScopedDockLayoutBlob(records->second.front()->blob);
            if (valid.IsOk()) {
                decision.mode = EditorDockHostRestoreMode::NativeBlob;
                decision.blob = records->second.front()->blob;
            } else {
                decision.diagnostic =
                    "Invalid native dock layout; deterministic preset required for host " +
                    std::to_string(dockHost.Value()) + ": " +
                    std::string(valid.GetError().Message());
            }
        }
        if (!decision.diagnostic.empty()) {
            plan.diagnostics.push_back(decision.diagnostic);
        }
        plan.dockHosts.push_back(std::move(decision));
    }
    for (const auto& [dockHost, records] : blobs) {
        if (!std::ranges::binary_search(expected, dockHost)) {
            plan.diagnostics.push_back("Ignored native dock layout for unknown host " +
                                       std::to_string(dockHost.Value()));
        }
    }
    return Result<EditorWorkspaceLayoutRestorePlan>::Ok(std::move(plan));
}

auto ResolveEditorPersistedWindowPlacement(const EditorPersistedWindowPlacement& persisted,
                                           std::span<const platform::DisplaySnapshot> displays)
    -> Result<EditorResolvedWindowPlacement> {
    if (!PersistedPlacementValid(persisted)) {
        return PersistenceError<EditorResolvedWindowPlacement>(
            ErrorCode::InvalidData, "Persisted editor window placement is invalid");
    }
    if (displays.empty()) {
        return PersistenceError<EditorResolvedWindowPlacement>(
            ErrorCode::InvalidState, "Editor window placement recovery requires a display");
    }
    for (const auto& display : displays) {
        if (!display.id.IsValid() || display.usableBounds.width == 0 ||
            display.usableBounds.height == 0 || !std::isfinite(display.dpiScale) ||
            display.dpiScale <= 0.0F) {
            return PersistenceError<EditorResolvedWindowPlacement>(
                ErrorCode::InvalidData,
                "Editor window placement recovery received invalid display state");
        }
    }

    const platform::DisplaySnapshot* selected = nullptr;
    bool exactSource = false;
    for (const auto& display : displays) {
        if (display.usableBounds == persisted.sourceUsableBounds) {
            selected = &display;
            exactSource = true;
            break;
        }
    }
    std::uint64_t bestArea = 0;
    if (selected == nullptr) {
        for (const auto& display : displays) {
            const auto area =
                RectangleIntersectionArea(persisted.logicalPlacement, display.usableBounds);
            if (area > bestArea) {
                bestArea = area;
                selected = &display;
            }
        }
    }
    if (selected == nullptr) {
        const auto primary = std::ranges::find(displays, true, &platform::DisplaySnapshot::primary);
        selected = primary != displays.end() ? &*primary : &displays.front();
    }

    auto placement = persisted.logicalPlacement;
    placement.width = std::min(placement.width, selected->usableBounds.width);
    placement.height = std::min(placement.height, selected->usableBounds.height);
    placement.x = ClampCoordinate(placement.x, selected->usableBounds.x,
                                  selected->usableBounds.width, placement.width);
    placement.y = ClampCoordinate(placement.y, selected->usableBounds.y,
                                  selected->usableBounds.height, placement.height);

    const bool clamped = placement.x != persisted.logicalPlacement.x ||
                         placement.y != persisted.logicalPlacement.y ||
                         placement.width != persisted.logicalPlacement.width ||
                         placement.height != persisted.logicalPlacement.height;
    const bool dpiChanged = std::abs(selected->dpiScale - persisted.sourceDpiScale) > 0.0001F;
    EditorResolvedWindowPlacement result{
        .logicalPlacement = placement,
        .display = selected->id,
        .dpiScale = selected->dpiScale,
        .recovered = !exactSource || clamped || dpiChanged,
    };
    if (!exactSource) {
        result.diagnostic = "Persisted monitor is unavailable; selected a current display";
    }
    if (clamped) {
        if (!result.diagnostic.empty()) {
            result.diagnostic += "; ";
        }
        result.diagnostic += "window placement was clamped to the usable work area";
    }
    if (dpiChanged) {
        if (!result.diagnostic.empty()) {
            result.diagnostic += "; ";
        }
        result.diagnostic += "window DPI changed and current per-monitor DPI was selected";
    }
    return Result<EditorResolvedWindowPlacement>::Ok(std::move(result));
}

namespace {

[[nodiscard]] auto HexDigit(unsigned value) noexcept -> char {
    return static_cast<char>(value < 10 ? '0' + value : 'a' + (value - 10));
}

[[nodiscard]] auto EncodeToken(std::string_view value) -> std::string {
    if (value.empty()) {
        return "-";
    }
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(HexDigit(byte >> 4U));
        encoded.push_back(HexDigit(byte & 0x0FU));
    }
    return encoded;
}

[[nodiscard]] auto DecodeNibble(char value) noexcept -> std::optional<unsigned> {
    if (value >= '0' && value <= '9') {
        return static_cast<unsigned>(value - '0');
    }
    if (value >= 'a' && value <= 'f') {
        return static_cast<unsigned>(value - 'a' + 10);
    }
    if (value >= 'A' && value <= 'F') {
        return static_cast<unsigned>(value - 'A' + 10);
    }
    return std::nullopt;
}

[[nodiscard]] auto DecodeToken(std::string_view value, std::string_view field)
    -> Result<std::string> {
    if (value == "-") {
        return Result<std::string>::Ok({});
    }
    if (value.empty() || (value.size() % 2) != 0) {
        return PersistenceError<std::string>(ErrorCode::InvalidData,
                                             "Editor workspace layout has invalid hex data for " +
                                                 std::string(field));
    }
    std::string decoded;
    decoded.reserve(value.size() / 2);
    for (std::size_t index = 0; index < value.size(); index += 2) {
        const auto high = DecodeNibble(value[index]);
        const auto low = DecodeNibble(value[index + 1]);
        if (!high.has_value() || !low.has_value()) {
            return PersistenceError<std::string>(
                ErrorCode::InvalidData,
                "Editor workspace layout has invalid hex data for " + std::string(field));
        }
        decoded.push_back(static_cast<char>((*high << 4U) | *low));
    }
    return Result<std::string>::Ok(std::move(decoded));
}

[[nodiscard]] auto FormatFloat(float value) -> std::string {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
    return out.str();
}

class TokenReader final {
  public:
    explicit TokenReader(std::string_view text) : input_(std::string(text)) {}

    [[nodiscard]] auto Next(std::string_view field) -> Result<std::string> {
        std::string token;
        if (!(input_ >> token)) {
            return PersistenceError<std::string>(
                ErrorCode::InvalidData, "Editor workspace layout is missing " + std::string(field));
        }
        return Result<std::string>::Ok(std::move(token));
    }

    [[nodiscard]] auto Expect(std::string_view expected) -> Result<void> {
        auto token = Next(expected);
        if (token.IsErr()) {
            return Result<void>::Err(std::move(token).TakeError());
        }
        if (token.Unwrap() != expected) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Editor workspace layout expected '" +
                                              std::string(expected) + "'");
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto HasTrailingToken() -> bool {
        std::string token;
        return static_cast<bool>(input_ >> token);
    }

  private:
    std::istringstream input_;
};

template <typename T>
[[nodiscard]] auto ParseIntegerToken(std::string_view token, std::string_view field) -> Result<T> {
    T value{};
    const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
    if (error != std::errc{} || end != token.data() + token.size()) {
        return PersistenceError<T>(ErrorCode::InvalidData,
                                   "Editor workspace layout has invalid integer for " +
                                       std::string(field));
    }
    return Result<T>::Ok(value);
}

template <typename T>
[[nodiscard]] auto ReadInteger(TokenReader& reader, std::string_view field) -> Result<T> {
    auto token = reader.Next(field);
    if (token.IsErr()) {
        return Result<T>::Err(std::move(token).TakeError());
    }
    return ParseIntegerToken<T>(token.Unwrap(), field);
}

[[nodiscard]] auto ReadCount(TokenReader& reader, std::string_view field) -> Result<std::size_t> {
    auto count = ReadInteger<std::size_t>(reader, field);
    if (count.IsErr()) {
        return count;
    }
    if (count.Unwrap() > kMaximumRecordCount) {
        return PersistenceError<std::size_t>(
            ErrorCode::InvalidData,
            "Editor workspace layout record count exceeds the supported bound");
    }
    return count;
}

[[nodiscard]] auto ReadBool(TokenReader& reader, std::string_view field) -> Result<bool> {
    auto value = ReadInteger<unsigned>(reader, field);
    if (value.IsErr()) {
        return Result<bool>::Err(std::move(value).TakeError());
    }
    if (value.Unwrap() > 1) {
        return PersistenceError<bool>(ErrorCode::InvalidData,
                                      "Editor workspace layout boolean is not 0 or 1");
    }
    return Result<bool>::Ok(value.Unwrap() != 0);
}

[[nodiscard]] auto ReadFloat(TokenReader& reader, std::string_view field) -> Result<float> {
    auto token = reader.Next(field);
    if (token.IsErr()) {
        return Result<float>::Err(std::move(token).TakeError());
    }
    float value = 0.0F;
    const auto& text = token.Unwrap();
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
        return PersistenceError<float>(ErrorCode::InvalidData,
                                       "Editor workspace layout has invalid float for " +
                                           std::string(field));
    }
    return Result<float>::Ok(value);
}

[[nodiscard]] auto ReadEncoded(TokenReader& reader, std::string_view field) -> Result<std::string> {
    auto token = reader.Next(field);
    if (token.IsErr()) {
        return Result<std::string>::Err(std::move(token).TakeError());
    }
    return DecodeToken(token.Unwrap(), field);
}

template <typename Enum>
[[nodiscard]] auto ReadEnum(TokenReader& reader, Enum maximum, std::string_view field)
    -> Result<Enum> {
    auto value = ReadInteger<std::uint32_t>(reader, field);
    if (value.IsErr()) {
        return Result<Enum>::Err(std::move(value).TakeError());
    }
    if (value.Unwrap() > static_cast<std::uint32_t>(maximum)) {
        return PersistenceError<Enum>(ErrorCode::InvalidData,
                                      "Editor workspace layout has unsupported enum value for " +
                                          std::string(field));
    }
    return Result<Enum>::Ok(static_cast<Enum>(value.Unwrap()));
}

enum class PersistedDocumentIdentityKind : std::uint8_t {
    None,
    Asset,
    ProjectRelativePath,
    ExternalPath,
};

void WriteDocumentBinding(std::ostream& out,
                          const std::optional<editor_framework::EditorDocumentId>& binding) {
    if (!binding.has_value()) {
        out << " 0 0 -";
        return;
    }
    out << ' ';
    if (!binding->asset.IsNull()) {
        out << static_cast<unsigned>(PersistedDocumentIdentityKind::Asset) << ' '
            << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(core::FormatGuid(binding->asset));
    } else if (!binding->projectRelativeSourcePath.empty()) {
        out << static_cast<unsigned>(PersistedDocumentIdentityKind::ProjectRelativePath) << ' '
            << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(binding->projectRelativeSourcePath);
    } else {
        out << static_cast<unsigned>(PersistedDocumentIdentityKind::ExternalPath) << ' '
            << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(binding->externalSourcePath);
    }
}

[[nodiscard]] auto ReadDocumentBinding(TokenReader& reader)
    -> Result<std::optional<editor_framework::EditorDocumentId>> {
    auto kind = ReadEnum(reader, PersistedDocumentIdentityKind::ExternalPath, "document identity");
    auto type = ReadEnum(reader, editor_framework::EditorDocumentType::Timeline, "document type");
    auto data = ReadEncoded(reader, "document identity data");
    if (kind.IsErr()) {
        return Result<std::optional<editor_framework::EditorDocumentId>>::Err(
            std::move(kind).TakeError());
    }
    if (type.IsErr()) {
        return Result<std::optional<editor_framework::EditorDocumentId>>::Err(
            std::move(type).TakeError());
    }
    if (data.IsErr()) {
        return Result<std::optional<editor_framework::EditorDocumentId>>::Err(
            std::move(data).TakeError());
    }
    if (kind.Unwrap() == PersistedDocumentIdentityKind::None) {
        if (!data.Unwrap().empty()) {
            return PersistenceError<std::optional<editor_framework::EditorDocumentId>>(
                ErrorCode::InvalidData,
                "Editor workspace layout none document binding contains identity data");
        }
        return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::nullopt);
    }

    editor_framework::EditorDocumentId document;
    switch (kind.Unwrap()) {
    case PersistedDocumentIdentityKind::None:
        break;
    case PersistedDocumentIdentityKind::Asset: {
        auto asset = core::ParseAssetId(data.Unwrap());
        if (asset.IsErr()) {
            return Result<std::optional<editor_framework::EditorDocumentId>>::Err(
                std::move(asset).TakeError());
        }
        document = editor_framework::EditorDocumentId::FromAsset(type.Unwrap(), asset.Unwrap());
        break;
    }
    case PersistedDocumentIdentityKind::ProjectRelativePath:
        document =
            editor_framework::EditorDocumentId::FromRelativePath(type.Unwrap(), data.Unwrap());
        break;
    case PersistedDocumentIdentityKind::ExternalPath:
        document =
            editor_framework::EditorDocumentId::FromExternalPath(type.Unwrap(), data.Unwrap());
        break;
    }
    auto valid = document.Validate();
    if (valid.IsErr()) {
        return Result<std::optional<editor_framework::EditorDocumentId>>::Err(
            std::move(valid).TakeError());
    }
    return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::move(document));
}

[[nodiscard]] auto ReadWindowPlacement(TokenReader& reader)
    -> Result<EditorPersistedWindowPlacement> {
    auto x = ReadInteger<std::int32_t>(reader, "window x");
    auto y = ReadInteger<std::int32_t>(reader, "window y");
    auto width = ReadInteger<std::uint32_t>(reader, "window width");
    auto height = ReadInteger<std::uint32_t>(reader, "window height");
    auto maximized = ReadBool(reader, "window maximized");
    auto sourceX = ReadInteger<std::int32_t>(reader, "source work-area x");
    auto sourceY = ReadInteger<std::int32_t>(reader, "source work-area y");
    auto sourceWidth = ReadInteger<std::uint32_t>(reader, "source work-area width");
    auto sourceHeight = ReadInteger<std::uint32_t>(reader, "source work-area height");
    auto dpi = ReadFloat(reader, "source DPI scale");
    if (x.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(x).TakeError());
    if (y.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(y).TakeError());
    if (width.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(width).TakeError());
    if (height.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(height).TakeError());
    if (maximized.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(maximized).TakeError());
    if (sourceX.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(sourceX).TakeError());
    if (sourceY.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(sourceY).TakeError());
    if (sourceWidth.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(sourceWidth).TakeError());
    if (sourceHeight.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(sourceHeight).TakeError());
    if (dpi.IsErr())
        return Result<EditorPersistedWindowPlacement>::Err(std::move(dpi).TakeError());
    return Result<EditorPersistedWindowPlacement>::Ok({
        .logicalPlacement = {.x = x.Unwrap(),
                             .y = y.Unwrap(),
                             .width = width.Unwrap(),
                             .height = height.Unwrap(),
                             .maximized = maximized.Unwrap()},
        .sourceUsableBounds = {.x = sourceX.Unwrap(),
                               .y = sourceY.Unwrap(),
                               .width = sourceWidth.Unwrap(),
                               .height = sourceHeight.Unwrap()},
        .sourceDpiScale = dpi.Unwrap(),
    });
}

} // namespace

auto SerializeEditorWorkspaceLayout(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<std::string> {
    auto productValid = ValidateEditorWorkspaceLayoutDocument(bundle.product);
    if (productValid.IsErr()) {
        return Result<std::string>::Err(std::move(productValid).TakeError());
    }
    const auto expected = ExpectedDockHosts(bundle.product);
    std::unordered_set<dgui::DguiDockHostId> dockIds;
    const auto lookup = BuildProductLookup(bundle.product);
    if (bundle.dockHosts.size() != expected.size()) {
        return PersistenceError<std::string>(
            ErrorCode::InvalidData,
            "Editor workspace layout cannot persist incomplete native dock state");
    }
    for (const auto& dock : bundle.dockHosts) {
        const auto stable = lookup.dockStableIds.find(dock.dockHost);
        auto valid = dgui::ValidateDguiScopedDockLayoutBlob(dock.blob);
        if (!dock.dockHost.IsValid() || !std::ranges::binary_search(expected, dock.dockHost) ||
            !dockIds.insert(dock.dockHost).second || stable == lookup.dockStableIds.end() ||
            dock.blob.hostStableId != stable->second || valid.IsErr()) {
            return PersistenceError<std::string>(
                ErrorCode::InvalidData,
                "Editor workspace layout cannot persist invalid native dock state");
        }
    }

    std::ostringstream out;
    out << kMagic << ' ' << EditorWorkspaceLayoutDocumentV1::kSchemaVersion << '\n';
    out << "hosts " << bundle.product.hosts.size() << '\n';
    for (const auto& host : bundle.product.hosts) {
        out << "host " << host.id.Value() << ' ' << static_cast<unsigned>(host.kind) << ' '
            << EncodeToken(host.stableId) << ' '
            << (host.dockHost.has_value() ? host.dockHost->Value() : 0) << ' '
            << EncodeToken(host.dockHostStableId) << ' ' << (host.placement.has_value() ? 1 : 0);
        if (host.placement.has_value()) {
            const auto& placement = *host.placement;
            out << ' ' << placement.logicalPlacement.x << ' ' << placement.logicalPlacement.y << ' '
                << placement.logicalPlacement.width << ' ' << placement.logicalPlacement.height
                << ' ' << (placement.logicalPlacement.maximized ? 1 : 0) << ' '
                << placement.sourceUsableBounds.x << ' ' << placement.sourceUsableBounds.y << ' '
                << placement.sourceUsableBounds.width << ' ' << placement.sourceUsableBounds.height
                << ' ' << FormatFloat(placement.sourceDpiScale);
        }
        out << '\n';
    }
    out << "workspace_hosts " << bundle.product.workspaceRuntime.hosts.size() << '\n';
    for (const auto& host : bundle.product.workspaceRuntime.hosts) {
        out << "workspace_host " << host.id.Value() << ' ' << host.windowHost.Value() << ' '
            << (host.primary ? 1 : 0) << ' '
            << (host.activeTab.has_value() ? host.activeTab->Value() : 0) << ' '
            << host.orderedTabs.size();
        for (const auto workspace : host.orderedTabs) {
            out << ' ' << workspace.Value();
        }
        out << '\n';
    }
    out << "workspaces " << bundle.product.workspaces.size() << '\n';
    for (const auto& workspace : bundle.product.workspaces) {
        out << "workspace " << workspace.id.Value() << ' ' << static_cast<unsigned>(workspace.kind)
            << ' ' << EncodeToken(workspace.stableId) << ' ' << workspace.dockHost.Value() << ' '
            << EncodeToken(workspace.dockHostStableId) << ' ' << EncodeToken(workspace.presetId);
        WriteDocumentBinding(out, workspace.documentBinding);
        out << '\n';
    }
    out << "panes " << bundle.product.panes.size() << '\n';
    for (const auto& record : bundle.product.panes) {
        const auto& pane = record.state;
        out << "pane " << EncodeToken(record.stableId) << ' ' << pane.id.Value() << ' '
            << static_cast<unsigned>(pane.kind) << ' ' << static_cast<unsigned>(pane.workspaceKind)
            << ' ' << pane.workspace.Value() << ' ' << pane.dockPane.Value() << ' '
            << (pane.windowHost.has_value() ? pane.windowHost->Value() : 0) << ' '
            << (pane.dockHost.has_value() ? pane.dockHost->Value() : 0) << ' '
            << (pane.open ? 1 : 0) << ' ' << (pane.toolboxContextDeckExpanded ? 1 : 0) << ' '
            << (pane.returnAnchor.has_value() ? 1 : 0);
        if (pane.returnAnchor.has_value()) {
            const auto& anchor = *pane.returnAnchor;
            out << ' ' << anchor.workspace.Value() << ' ' << anchor.parentNode.Value() << ' '
                << (anchor.sibling.has_value() ? anchor.sibling->Value() : 0) << ' '
                << static_cast<unsigned>(anchor.splitDirection) << ' '
                << static_cast<unsigned>(anchor.placement) << ' ' << FormatFloat(anchor.splitRatio)
                << ' ' << anchor.tabIndex;
        }
        out << '\n';
    }
    out << "active "
        << (bundle.product.activeWorkspace.has_value() ? bundle.product.activeWorkspace->Value()
                                                       : 0)
        << ' ' << (bundle.product.activePane.has_value() ? bundle.product.activePane->Value() : 0)
        << '\n';
    out << "dock_hosts " << bundle.dockHosts.size() << '\n';
    for (const auto& dock : bundle.dockHosts) {
        out << "dock_host " << dock.dockHost.Value() << ' ' << dock.blob.schemaVersion << ' '
            << EncodeToken(dock.blob.hostStableId) << ' ' << EncodeToken(dock.blob.nativePayload)
            << '\n';
    }
    out << "end\n";
    return Result<std::string>::Ok(out.str());
}

auto DeserializeEditorWorkspaceLayout(std::string_view text)
    -> Result<EditorWorkspaceLayoutBundle> {
    if (text.empty() || text.size() > kMaximumFileBytes) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Editor workspace layout file size is invalid");
    }
    TokenReader reader(text);
    auto magic = reader.Next("file signature");
    if (magic.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(magic).TakeError());
    }
    if (magic.Unwrap() != kMagic) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Editor workspace layout signature is invalid");
    }
    auto schema = ReadInteger<std::uint32_t>(reader, "schema version");
    if (schema.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(schema).TakeError());
    }
    if (schema.Unwrap() != EditorWorkspaceLayoutDocumentV1::kSchemaVersion) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::SchemaVersionMismatch, "Editor workspace layout schema is unsupported");
    }

    EditorWorkspaceLayoutBundle bundle;
    bundle.product.schemaVersion = schema.Unwrap();
    if (auto expected = reader.Expect("hosts"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto hostCount = ReadCount(reader, "host count");
    if (hostCount.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(hostCount).TakeError());
    }
    bundle.product.hosts.reserve(hostCount.Unwrap());
    for (std::size_t index = 0; index < hostCount.Unwrap(); ++index) {
        if (auto expected = reader.Expect("host"); expected.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
        }
        auto id = ReadInteger<std::uint64_t>(reader, "window host id");
        auto kind = ReadEnum(reader, EditorWindowHostKind::Tool, "window host kind");
        auto stableId = ReadEncoded(reader, "window host stable id");
        auto dockId = ReadInteger<std::uint64_t>(reader, "tool dock host id");
        auto dockStableId = ReadEncoded(reader, "tool dock host stable id");
        auto hasPlacement = ReadBool(reader, "window placement presence");
        if (id.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(id).TakeError());
        if (kind.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(kind).TakeError());
        if (stableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(stableId).TakeError());
        if (dockId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockId).TakeError());
        if (dockStableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockStableId).TakeError());
        if (hasPlacement.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(hasPlacement).TakeError());
        EditorWindowHostRecord host{
            .id = EditorWindowHostId{id.Unwrap()},
            .kind = kind.Unwrap(),
            .stableId = std::move(stableId).Unwrap(),
            .dockHost = dockId.Unwrap() != 0 ? std::optional{dgui::DguiDockHostId{dockId.Unwrap()}}
                                             : std::nullopt,
            .dockHostStableId = std::move(dockStableId).Unwrap(),
        };
        if (hasPlacement.Unwrap()) {
            auto placement = ReadWindowPlacement(reader);
            if (placement.IsErr()) {
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(placement).TakeError());
            }
            host.placement = std::move(placement).Unwrap();
        }
        bundle.product.hosts.push_back(std::move(host));
    }

    if (auto expected = reader.Expect("workspace_hosts"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto workspaceHostCount = ReadCount(reader, "workspace host count");
    if (workspaceHostCount.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(workspaceHostCount).TakeError());
    }
    bundle.product.workspaceRuntime.hosts.reserve(workspaceHostCount.Unwrap());
    for (std::size_t index = 0; index < workspaceHostCount.Unwrap(); ++index) {
        if (auto expected = reader.Expect("workspace_host"); expected.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
        }
        auto id = ReadInteger<std::uint64_t>(reader, "workspace host id");
        auto window = ReadInteger<std::uint64_t>(reader, "workspace window host id");
        auto primary = ReadBool(reader, "workspace host primary");
        auto active = ReadInteger<std::uint64_t>(reader, "active workspace id");
        auto tabCount = ReadCount(reader, "workspace tab count");
        if (id.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(id).TakeError());
        if (window.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(window).TakeError());
        if (primary.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(primary).TakeError());
        if (active.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(active).TakeError());
        if (tabCount.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(tabCount).TakeError());
        EditorWorkspaceHostState host{
            .id = EditorWorkspaceHostId{id.Unwrap()},
            .windowHost = EditorWindowHostId{window.Unwrap()},
            .activeTab = active.Unwrap() != 0
                             ? std::optional{EditorWorkspaceInstanceId{active.Unwrap()}}
                             : std::nullopt,
            .primary = primary.Unwrap(),
        };
        host.orderedTabs.reserve(tabCount.Unwrap());
        for (std::size_t tab = 0; tab < tabCount.Unwrap(); ++tab) {
            auto workspace = ReadInteger<std::uint64_t>(reader, "ordered workspace id");
            if (workspace.IsErr()) {
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(workspace).TakeError());
            }
            host.orderedTabs.push_back(EditorWorkspaceInstanceId{workspace.Unwrap()});
        }
        bundle.product.workspaceRuntime.hosts.push_back(std::move(host));
    }

    if (auto expected = reader.Expect("workspaces"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto workspaceCount = ReadCount(reader, "workspace count");
    if (workspaceCount.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(workspaceCount).TakeError());
    }
    bundle.product.workspaces.reserve(workspaceCount.Unwrap());
    for (std::size_t index = 0; index < workspaceCount.Unwrap(); ++index) {
        if (auto expected = reader.Expect("workspace"); expected.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
        }
        auto id = ReadInteger<std::uint64_t>(reader, "workspace id");
        auto kind = ReadEnum(reader, EditorWorkspaceKind::Profiler, "workspace kind");
        auto stableId = ReadEncoded(reader, "workspace stable id");
        auto dockHost = ReadInteger<std::uint64_t>(reader, "workspace dock host id");
        auto dockStableId = ReadEncoded(reader, "workspace dock host stable id");
        auto presetId = ReadEncoded(reader, "workspace preset id");
        auto document = ReadDocumentBinding(reader);
        if (id.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(id).TakeError());
        if (kind.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(kind).TakeError());
        if (stableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(stableId).TakeError());
        if (dockHost.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockHost).TakeError());
        if (dockStableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockStableId).TakeError());
        if (presetId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(presetId).TakeError());
        if (document.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(document).TakeError());
        bundle.product.workspaces.push_back({
            .id = EditorWorkspaceInstanceId{id.Unwrap()},
            .kind = kind.Unwrap(),
            .stableId = std::move(stableId).Unwrap(),
            .dockHost = dgui::DguiDockHostId{dockHost.Unwrap()},
            .dockHostStableId = std::move(dockStableId).Unwrap(),
            .presetId = std::move(presetId).Unwrap(),
            .documentBinding = std::move(document).Unwrap(),
        });
    }

    if (auto expected = reader.Expect("panes"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto paneCount = ReadCount(reader, "pane count");
    if (paneCount.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(paneCount).TakeError());
    }
    bundle.product.panes.reserve(paneCount.Unwrap());
    for (std::size_t index = 0; index < paneCount.Unwrap(); ++index) {
        if (auto expected = reader.Expect("pane"); expected.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
        }
        auto stableId = ReadEncoded(reader, "pane stable id");
        auto id = ReadInteger<std::uint64_t>(reader, "pane id");
        auto kind = ReadEnum(reader, EditorPaneKind::FrameInspector, "pane kind");
        auto workspaceKind = ReadEnum(reader, EditorWorkspaceKind::Profiler, "pane workspace kind");
        auto workspace = ReadInteger<std::uint64_t>(reader, "pane workspace id");
        auto dockPane = ReadInteger<std::uint64_t>(reader, "dock pane id");
        auto windowHost = ReadInteger<std::uint64_t>(reader, "pane window host id");
        auto dockHost = ReadInteger<std::uint64_t>(reader, "pane dock host id");
        auto open = ReadBool(reader, "pane open");
        auto toolboxExpanded = ReadBool(reader, "toolbox context deck expanded");
        auto hasAnchor = ReadBool(reader, "return anchor presence");
        if (stableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(stableId).TakeError());
        if (id.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(id).TakeError());
        if (kind.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(kind).TakeError());
        if (workspaceKind.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(workspaceKind).TakeError());
        if (workspace.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(workspace).TakeError());
        if (dockPane.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockPane).TakeError());
        if (windowHost.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(windowHost).TakeError());
        if (dockHost.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockHost).TakeError());
        if (open.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(open).TakeError());
        if (toolboxExpanded.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(toolboxExpanded).TakeError());
        if (hasAnchor.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(hasAnchor).TakeError());
        EditorPaneInstanceState pane{
            .id = EditorPaneInstanceId{id.Unwrap()},
            .kind = kind.Unwrap(),
            .workspaceKind = workspaceKind.Unwrap(),
            .workspace = EditorWorkspaceInstanceId{workspace.Unwrap()},
            .dockPane = dgui::DguiDockPaneId{dockPane.Unwrap()},
            .windowHost = windowHost.Unwrap() != 0
                              ? std::optional{EditorWindowHostId{windowHost.Unwrap()}}
                              : std::nullopt,
            .dockHost = dockHost.Unwrap() != 0
                            ? std::optional{dgui::DguiDockHostId{dockHost.Unwrap()}}
                            : std::nullopt,
            .open = open.Unwrap(),
            .toolboxContextDeckExpanded = toolboxExpanded.Unwrap(),
        };
        if (hasAnchor.Unwrap()) {
            auto anchorWorkspace = ReadInteger<std::uint64_t>(reader, "return workspace id");
            auto parent = ReadInteger<std::uint64_t>(reader, "return parent node id");
            auto sibling = ReadInteger<std::uint64_t>(reader, "return sibling pane id");
            auto split =
                ReadEnum(reader, EditorDockSplitDirection::Vertical, "return split direction");
            auto placement =
                ReadEnum(reader, EditorDockPlacementRelative::After, "return placement");
            auto ratio = ReadFloat(reader, "return split ratio");
            auto tab = ReadInteger<std::size_t>(reader, "return tab index");
            if (anchorWorkspace.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(
                    std::move(anchorWorkspace).TakeError());
            if (parent.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(parent).TakeError());
            if (sibling.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(sibling).TakeError());
            if (split.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(split).TakeError());
            if (placement.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(placement).TakeError());
            if (ratio.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(ratio).TakeError());
            if (tab.IsErr())
                return Result<EditorWorkspaceLayoutBundle>::Err(std::move(tab).TakeError());
            pane.returnAnchor = EditorDockReturnAnchor{
                .workspace = EditorWorkspaceInstanceId{anchorWorkspace.Unwrap()},
                .parentNode = dgui::DguiDockSemanticNodeId{parent.Unwrap()},
                .sibling = sibling.Unwrap() != 0
                               ? std::optional{EditorPaneInstanceId{sibling.Unwrap()}}
                               : std::nullopt,
                .splitDirection = split.Unwrap(),
                .placement = placement.Unwrap(),
                .splitRatio = ratio.Unwrap(),
                .tabIndex = tab.Unwrap(),
            };
        }
        bundle.product.panes.push_back(
            {.stableId = std::move(stableId).Unwrap(), .state = std::move(pane)});
    }

    if (auto expected = reader.Expect("active"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto activeWorkspace = ReadInteger<std::uint64_t>(reader, "last active workspace");
    auto activePane = ReadInteger<std::uint64_t>(reader, "last active pane");
    if (activeWorkspace.IsErr())
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(activeWorkspace).TakeError());
    if (activePane.IsErr())
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(activePane).TakeError());
    if (activeWorkspace.Unwrap() != 0) {
        bundle.product.activeWorkspace = EditorWorkspaceInstanceId{activeWorkspace.Unwrap()};
    }
    if (activePane.Unwrap() != 0) {
        bundle.product.activePane = EditorPaneInstanceId{activePane.Unwrap()};
    }

    if (auto expected = reader.Expect("dock_hosts"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    auto dockHostCount = ReadCount(reader, "dock host count");
    if (dockHostCount.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockHostCount).TakeError());
    }
    bundle.dockHosts.reserve(dockHostCount.Unwrap());
    for (std::size_t index = 0; index < dockHostCount.Unwrap(); ++index) {
        if (auto expected = reader.Expect("dock_host"); expected.IsErr()) {
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
        }
        auto dockHost = ReadInteger<std::uint64_t>(reader, "dock host id");
        auto blobSchema = ReadInteger<std::uint32_t>(reader, "dock blob schema");
        auto stableId = ReadEncoded(reader, "dock blob host identity");
        auto payload = ReadEncoded(reader, "dock native payload");
        if (dockHost.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(dockHost).TakeError());
        if (blobSchema.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(blobSchema).TakeError());
        if (stableId.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(stableId).TakeError());
        if (payload.IsErr())
            return Result<EditorWorkspaceLayoutBundle>::Err(std::move(payload).TakeError());
        bundle.dockHosts.push_back({
            .dockHost = dgui::DguiDockHostId{dockHost.Unwrap()},
            .blob = {.schemaVersion = blobSchema.Unwrap(),
                     .hostStableId = std::move(stableId).Unwrap(),
                     .nativePayload = std::move(payload).Unwrap()},
        });
    }
    if (auto expected = reader.Expect("end"); expected.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(expected).TakeError());
    }
    if (reader.HasTrailingToken()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Editor workspace layout contains trailing data");
    }
    auto productValid = ValidateEditorWorkspaceLayoutDocument(bundle.product);
    if (productValid.IsErr()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(std::move(productValid).TakeError());
    }
    return Result<EditorWorkspaceLayoutBundle>::Ok(std::move(bundle));
}

auto SaveEditorWorkspaceLayoutAtomic(const EditorWorkspaceLayoutBundle& bundle,
                                     const std::filesystem::path& path) -> Result<void> {
    if (path.empty()) {
        return PersistenceError<void>(ErrorCode::InvalidPath,
                                      "Editor workspace layout path is empty");
    }
    auto serialized = SerializeEditorWorkspaceLayout(bundle);
    if (serialized.IsErr()) {
        return Result<void>::Err(std::move(serialized).TakeError());
    }
    auto written =
        io::WriteTextFileAtomic(path, serialized.Unwrap(), "SaveEditorWorkspaceLayoutAtomic");
    if (written.IsErr()) {
        return Result<void>::Err(std::move(written).TakeError());
    }
    return Result<void>::Ok();
}

auto LoadEditorWorkspaceLayout(const std::filesystem::path& path)
    -> Result<EditorWorkspaceLayoutBundle> {
    if (path.empty()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidPath, "Editor workspace layout path is empty");
    }
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        const auto code = sizeError == std::errc::no_such_file_or_directory
                              ? ErrorCode::FileNotFound
                              : ErrorCode::PlatformFailure;
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            code, "Cannot read editor workspace layout: " + path.generic_string());
    }
    if (size == 0 || size > kMaximumFileBytes ||
        size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Editor workspace layout file size is invalid");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::PermissionDenied,
            "Cannot open editor workspace layout: " + path.generic_string());
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    input.read(text.data(), static_cast<std::streamsize>(size));
    if (!input || input.gcount() != static_cast<std::streamsize>(size)) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::PlatformFailure,
            "Cannot completely read editor workspace layout: " + path.generic_string());
    }
    return DeserializeEditorWorkspaceLayout(text);
}

} // namespace duct::editor
