#include "editor_workspace_persistence.h"

#include "editor_workspace_host_reducer.h"
#include "editor_workspace_persistence_v1.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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
#include <set>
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

[[nodiscard]] auto StableIdValid(std::string_view value) noexcept -> bool {
    return !value.empty() && value.find('\0') == std::string_view::npos;
}

[[nodiscard]] constexpr auto WindowHostKindValid(EditorWindowHostKind kind) noexcept -> bool {
    return kind >= EditorWindowHostKind::PrimaryEditor && kind <= EditorWindowHostKind::Tool;
}

[[nodiscard]] constexpr auto WorkspaceKindValid(EditorWorkspaceKind kind) noexcept -> bool {
    return kind >= EditorWorkspaceKind::Scene && kind <= EditorWorkspaceKind::Profiler;
}

[[nodiscard]] constexpr auto PaneKindValid(EditorPaneKind kind) noexcept -> bool {
    return kind >= EditorPaneKind::SceneViewport && kind <= EditorPaneKind::FrameInspector;
}

[[nodiscard]] constexpr auto SplitDirectionValid(EditorDockSplitDirection value) noexcept -> bool {
    return value >= EditorDockSplitDirection::None && value <= EditorDockSplitDirection::Vertical;
}

[[nodiscard]] constexpr auto PlacementRelativeValid(EditorDockPlacementRelative value) noexcept
    -> bool {
    return value >= EditorDockPlacementRelative::Tab && value <= EditorDockPlacementRelative::After;
}

[[nodiscard]] auto PersistedPlacementValid(const EditorPersistedWindowPlacement& value) noexcept
    -> bool {
    return value.logicalPlacement.width > 0 && value.logicalPlacement.height > 0 &&
           value.sourceUsableBounds.width > 0 && value.sourceUsableBounds.height > 0 &&
           std::isfinite(value.sourceDpiScale) && value.sourceDpiScale > 0.0F;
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

struct ProductLookup {
    std::unordered_map<EditorWindowHostId, const EditorWindowHostRecord*> hosts;
    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceRecord*> workspaces;
    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceHostState*> owners;
    std::unordered_map<dgui::DguiDockHostId, std::string_view> dockStableIds;
};

[[nodiscard]] auto BuildLookup(const EditorWorkspaceLayoutDocument& document) -> ProductLookup {
    ProductLookup result;
    for (const auto& host : document.hosts) {
        result.hosts.emplace(host.id, &host);
        if (host.dockHost.has_value()) {
            result.dockStableIds.emplace(*host.dockHost, host.dockHostStableId);
        }
    }
    for (const auto& workspace : document.workspaces) {
        result.workspaces.emplace(workspace.id, &workspace);
        for (const auto& region : workspace.dockRegions) {
            result.dockStableIds.emplace(region.dockHost, region.dockHostStableId);
        }
    }
    for (const auto& host : document.workspaceRuntime.hosts) {
        for (const auto workspace : host.orderedTabs) {
            result.owners.emplace(workspace, &host);
        }
    }
    return result;
}

[[nodiscard]] auto ExpectedDockHosts(const EditorWorkspaceLayoutDocument& document)
    -> std::vector<dgui::DguiDockHostId> {
    std::vector<dgui::DguiDockHostId> result;
    for (const auto& workspace : document.workspaces) {
        for (const auto& region : workspace.dockRegions) {
            result.push_back(region.dockHost);
        }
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

[[nodiscard]] auto RegionRecord(const EditorWorkspaceRecord& workspace, EditorDockRegion region)
    -> const EditorWorkspaceDockRegionRecord* {
    const auto found =
        std::ranges::find(workspace.dockRegions, region, &EditorWorkspaceDockRegionRecord::region);
    return found == workspace.dockRegions.end() ? nullptr : &*found;
}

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
    if (value.empty() || value.size() % 2 != 0) {
        return PersistenceError<std::string>(
            ErrorCode::InvalidData, "Invalid encoded workspace field: " + std::string(field));
    }
    std::string decoded;
    decoded.reserve(value.size() / 2);
    for (std::size_t index = 0; index < value.size(); index += 2) {
        const auto high = DecodeNibble(value[index]);
        const auto low = DecodeNibble(value[index + 1]);
        if (!high.has_value() || !low.has_value()) {
            return PersistenceError<std::string>(
                ErrorCode::InvalidData, "Invalid encoded workspace field: " + std::string(field));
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
        std::string value;
        if (!(input_ >> value)) {
            return PersistenceError<std::string>(
                ErrorCode::InvalidData, "Workspace layout is missing " + std::string(field));
        }
        return Result<std::string>::Ok(std::move(value));
    }

    [[nodiscard]] auto Expect(std::string_view expected) -> Result<void> {
        DUCT_TRY_ASSIGN(auto value, Next(expected));
        if (value != expected) {
            return PersistenceError<void>(ErrorCode::InvalidData, "Workspace layout expected '" +
                                                                      std::string(expected) + "'");
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto HasTrailingToken() -> bool {
        std::string value;
        return static_cast<bool>(input_ >> value);
    }

  private:
    std::istringstream input_;
};

template <typename T>
[[nodiscard]] auto ParseInteger(std::string_view text, std::string_view field) -> Result<T> {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return PersistenceError<T>(ErrorCode::InvalidData,
                                   "Invalid workspace integer: " + std::string(field));
    }
    return Result<T>::Ok(value);
}

template <typename T>
[[nodiscard]] auto ReadInteger(TokenReader& reader, std::string_view field) -> Result<T> {
    DUCT_TRY_ASSIGN(auto text, reader.Next(field));
    return ParseInteger<T>(text, field);
}

[[nodiscard]] auto ReadCount(TokenReader& reader, std::string_view field) -> Result<std::size_t> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<std::size_t>(reader, field));
    if (value > kMaximumRecordCount) {
        return PersistenceError<std::size_t>(ErrorCode::InvalidData,
                                             "Workspace record count exceeds its bound");
    }
    return Result<std::size_t>::Ok(value);
}

[[nodiscard]] auto ReadBool(TokenReader& reader, std::string_view field) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<unsigned>(reader, field));
    if (value > 1U) {
        return PersistenceError<bool>(ErrorCode::InvalidData,
                                      "Workspace boolean must be zero or one");
    }
    return Result<bool>::Ok(value != 0U);
}

[[nodiscard]] auto ReadFloat(TokenReader& reader, std::string_view field) -> Result<float> {
    DUCT_TRY_ASSIGN(auto text, reader.Next(field));
    float value = 0.0F;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
        return PersistenceError<float>(ErrorCode::InvalidData,
                                       "Invalid workspace float: " + std::string(field));
    }
    return Result<float>::Ok(value);
}

[[nodiscard]] auto ReadEncoded(TokenReader& reader, std::string_view field) -> Result<std::string> {
    DUCT_TRY_ASSIGN(auto text, reader.Next(field));
    return DecodeToken(text, field);
}

template <typename Enum>
[[nodiscard]] auto ReadEnum(TokenReader& reader, Enum maximum, std::string_view field)
    -> Result<Enum> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<std::uint32_t>(reader, field));
    if (value > static_cast<std::uint32_t>(maximum)) {
        return PersistenceError<Enum>(ErrorCode::InvalidData,
                                      "Unsupported workspace enum: " + std::string(field));
    }
    return Result<Enum>::Ok(static_cast<Enum>(value));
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
    } else if (!binding->asset.IsNull()) {
        out << ' ' << static_cast<unsigned>(PersistedDocumentIdentityKind::Asset) << ' '
            << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(core::FormatGuid(binding->asset));
    } else if (!binding->projectRelativeSourcePath.empty()) {
        out << ' ' << static_cast<unsigned>(PersistedDocumentIdentityKind::ProjectRelativePath)
            << ' ' << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(binding->projectRelativeSourcePath);
    } else {
        out << ' ' << static_cast<unsigned>(PersistedDocumentIdentityKind::ExternalPath) << ' '
            << static_cast<unsigned>(binding->type) << ' '
            << EncodeToken(binding->externalSourcePath);
    }
}

[[nodiscard]] auto ReadDocumentBinding(TokenReader& reader)
    -> Result<std::optional<editor_framework::EditorDocumentId>> {
    DUCT_TRY_ASSIGN(auto kind, ReadEnum(reader, PersistedDocumentIdentityKind::ExternalPath,
                                        "document identity kind"));
    DUCT_TRY_ASSIGN(auto type, ReadEnum(reader, editor_framework::EditorDocumentType::Timeline,
                                        "document type"));
    DUCT_TRY_ASSIGN(auto data, ReadEncoded(reader, "document identity"));
    if (kind == PersistedDocumentIdentityKind::None) {
        if (!data.empty()) {
            return PersistenceError<std::optional<editor_framework::EditorDocumentId>>(
                ErrorCode::InvalidData, "Empty document binding contains identity data");
        }
        return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::nullopt);
    }

    editor_framework::EditorDocumentId document;
    if (kind == PersistedDocumentIdentityKind::Asset) {
        DUCT_TRY_ASSIGN(auto asset, core::ParseAssetId(data));
        document = editor_framework::EditorDocumentId::FromAsset(type, asset);
    } else if (kind == PersistedDocumentIdentityKind::ProjectRelativePath) {
        document = editor_framework::EditorDocumentId::FromRelativePath(type, data);
    } else {
        document = editor_framework::EditorDocumentId::FromExternalPath(type, data);
    }
    DUCT_TRY(document.Validate());
    return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::move(document));
}

void WriteWindowPlacement(std::ostream& out, const EditorPersistedWindowPlacement& placement) {
    out << ' ' << placement.logicalPlacement.x << ' ' << placement.logicalPlacement.y << ' '
        << placement.logicalPlacement.width << ' ' << placement.logicalPlacement.height << ' '
        << (placement.logicalPlacement.maximized ? 1 : 0) << ' ' << placement.sourceUsableBounds.x
        << ' ' << placement.sourceUsableBounds.y << ' ' << placement.sourceUsableBounds.width << ' '
        << placement.sourceUsableBounds.height << ' ' << FormatFloat(placement.sourceDpiScale);
}

[[nodiscard]] auto ReadWindowPlacement(TokenReader& reader)
    -> Result<EditorPersistedWindowPlacement> {
    DUCT_TRY_ASSIGN(auto x, ReadInteger<std::int32_t>(reader, "window x"));
    DUCT_TRY_ASSIGN(auto y, ReadInteger<std::int32_t>(reader, "window y"));
    DUCT_TRY_ASSIGN(auto width, ReadInteger<std::uint32_t>(reader, "window width"));
    DUCT_TRY_ASSIGN(auto height, ReadInteger<std::uint32_t>(reader, "window height"));
    DUCT_TRY_ASSIGN(auto maximized, ReadBool(reader, "window maximized"));
    DUCT_TRY_ASSIGN(auto sourceX, ReadInteger<std::int32_t>(reader, "source x"));
    DUCT_TRY_ASSIGN(auto sourceY, ReadInteger<std::int32_t>(reader, "source y"));
    DUCT_TRY_ASSIGN(auto sourceWidth, ReadInteger<std::uint32_t>(reader, "source width"));
    DUCT_TRY_ASSIGN(auto sourceHeight, ReadInteger<std::uint32_t>(reader, "source height"));
    DUCT_TRY_ASSIGN(auto dpi, ReadFloat(reader, "source DPI"));
    return Result<EditorPersistedWindowPlacement>::Ok({
        .logicalPlacement =
            {.x = x, .y = y, .width = width, .height = height, .maximized = maximized},
        .sourceUsableBounds =
            {.x = sourceX, .y = sourceY, .width = sourceWidth, .height = sourceHeight},
        .sourceDpiScale = dpi,
    });
}

[[nodiscard]] auto ValidateBundleHostSet(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<void> {
    const auto expected = ExpectedDockHosts(bundle.product);
    const auto lookup = BuildLookup(bundle.product);
    if (bundle.dockHosts.size() != expected.size()) {
        return PersistenceError<void>(ErrorCode::InvalidData,
                                      "Workspace layout dock host set is incomplete");
    }
    std::unordered_set<dgui::DguiDockHostId> found;
    for (const auto& record : bundle.dockHosts) {
        const auto stable = lookup.dockStableIds.find(record.dockHost);
        if (!record.dockHost.IsValid() || !std::ranges::binary_search(expected, record.dockHost) ||
            !found.insert(record.dockHost).second || stable == lookup.dockStableIds.end()) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Workspace layout contains an unknown dock host");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateSerializableDockHosts(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<void> {
    DUCT_TRY(ValidateBundleHostSet(bundle));
    const auto lookup = BuildLookup(bundle.product);
    for (const auto& record : bundle.dockHosts) {
        if (!record.blob.has_value()) {
            continue;
        }
        DUCT_TRY(dgui::ValidateDguiScopedDockLayoutBlob(*record.blob));
        if (record.blob->hostStableId != lookup.dockStableIds.at(record.dockHost)) {
            return PersistenceError<void>(
                ErrorCode::InvalidData,
                "Workspace native layout identity does not match its dock host");
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateEditorWorkspaceLayoutDocument(const EditorWorkspaceLayoutDocument& document)
    -> Result<void> {
    if (document.schemaVersion != EditorWorkspaceLayoutDocument::kSchemaVersion) {
        return PersistenceError<void>(ErrorCode::SchemaVersionMismatch,
                                      "Editor workspace layout schema is unsupported");
    }
    if (document.hosts.empty() || document.workspaces.empty()) {
        return PersistenceError<void>(ErrorCode::InvalidData,
                                      "Workspace layout requires hosts and workspaces");
    }
    DUCT_TRY(ValidateEditorWorkspaceRuntimeState(document.workspaceRuntime));
    DUCT_TRY_ASSIGN(auto catalog, EditorPaneCatalog::CreateBuiltIn());

    std::unordered_map<EditorWindowHostId, const EditorWindowHostRecord*> hosts;
    std::unordered_set<std::string> hostStableIds;
    std::unordered_set<dgui::DguiDockHostId> dockIds;
    std::unordered_set<std::string> dockStableIds;
    std::size_t primaryCount = 0;
    for (const auto& host : document.hosts) {
        const bool tool = host.kind == EditorWindowHostKind::Tool;
        if (!host.id.IsValid() || !WindowHostKindValid(host.kind) ||
            !StableIdValid(host.stableId) || !hosts.emplace(host.id, &host).second ||
            !hostStableIds.insert(host.stableId).second || tool != host.dockHost.has_value() ||
            tool != !host.dockHostStableId.empty() ||
            (host.placement.has_value() && !PersistedPlacementValid(*host.placement))) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Window host record is invalid or duplicated");
        }
        if (host.kind == EditorWindowHostKind::PrimaryEditor) {
            ++primaryCount;
        }
        if (tool && (!host.dockHost->IsValid() || !dockIds.insert(*host.dockHost).second ||
                     !StableIdValid(host.dockHostStableId) ||
                     !dockStableIds.insert(host.dockHostStableId).second)) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Tool host dock identity is invalid or duplicated");
        }
    }
    if (primaryCount != 1) {
        return PersistenceError<void>(ErrorCode::InvalidData,
                                      "Workspace layout requires one primary window host");
    }

    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceRecord*> workspaces;
    std::unordered_set<std::string> workspaceStableIds;
    for (const auto& workspace : document.workspaces) {
        if (!workspace.id.IsValid() || !WorkspaceKindValid(workspace.kind) ||
            !StableIdValid(workspace.stableId) ||
            !workspaces.emplace(workspace.id, &workspace).second ||
            !workspaceStableIds.insert(workspace.stableId).second ||
            workspace.dockRegions.size() != 3 ||
            !std::isfinite(workspace.shellState.panelWidthLogical) ||
            workspace.shellState.panelWidthLogical <= 0.0F ||
            !std::isfinite(workspace.shellState.utilityHeightLogical) ||
            workspace.shellState.utilityHeightLogical <= 0.0F) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Workspace record is invalid or duplicated");
        }
        std::array<bool, 3> regions{};
        for (const auto& region : workspace.dockRegions) {
            const auto index = static_cast<std::size_t>(region.region);
            if (!IsValidEditorDockRegion(region.region) || regions[index] ||
                !region.dockHost.IsValid() || !dockIds.insert(region.dockHost).second ||
                !StableIdValid(region.dockHostStableId) || !StableIdValid(region.presetId) ||
                !dockStableIds.insert(region.dockHostStableId).second) {
                return PersistenceError<void>(
                    ErrorCode::InvalidData,
                    "Workspace region records must be complete and globally unique");
            }
            regions[index] = true;
        }
        if (!std::ranges::all_of(regions, std::identity{})) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Workspace is missing a required dock region");
        }
        if (workspace.documentBinding.has_value()) {
            DUCT_TRY(workspace.documentBinding->Validate());
        }
    }

    std::unordered_map<EditorWorkspaceInstanceId, const EditorWorkspaceHostState*> owners;
    for (const auto& owner : document.workspaceRuntime.hosts) {
        if (!hosts.contains(owner.windowHost)) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Workspace host references an unknown window host");
        }
        for (const auto workspace : owner.orderedTabs) {
            if (!workspaces.contains(workspace) || !owners.emplace(workspace, &owner).second) {
                return PersistenceError<void>(ErrorCode::InvalidData,
                                              "Workspace ownership is missing or duplicated");
            }
        }
    }
    if (owners.size() != workspaces.size()) {
        return PersistenceError<void>(ErrorCode::InvalidData,
                                      "Every workspace must belong to one workspace host");
    }

    std::unordered_set<std::string> paneStableIds;
    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::set<std::pair<EditorWorkspaceInstanceId, EditorPaneKind>> singletons;
    for (const auto& record : document.panes) {
        const auto workspace = workspaces.find(record.state.workspace);
        if (!StableIdValid(record.stableId) || !paneStableIds.insert(record.stableId).second ||
            !record.state.id.IsValid() || !paneIds.insert(record.state.id).second ||
            !record.state.dockPane.IsValid() || !dockPaneIds.insert(record.state.dockPane).second ||
            !PaneKindValid(record.state.kind) || workspace == workspaces.end() ||
            workspace->second->kind != record.state.workspaceKind) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Pane record identity or workspace is invalid");
        }
        DUCT_TRY_ASSIGN(auto definition, catalog.Definition(record.state.kind));
        DUCT_TRY_ASSIGN(auto supported,
                        catalog.SupportsWorkspace(record.state.kind, record.state.workspaceKind));
        if (!supported) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Pane kind is incompatible with its workspace");
        }
        if (definition.get().multiplicity == EditorPaneMultiplicity::SinglePerWorkspace &&
            !singletons.emplace(record.state.workspace, record.state.kind).second) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Singleton pane is duplicated in a workspace");
        }
        const bool hasWindow = record.state.windowHost.has_value();
        const bool hasDock = record.state.dockHost.has_value();
        const auto* region = RegionRecord(*workspace->second, definition.get().region);
        if (record.state.open != hasWindow || hasWindow != hasDock ||
            (record.state.open &&
             (*record.state.windowHost != owners.at(record.state.workspace)->windowHost ||
              region == nullptr || *record.state.dockHost != region->dockHost))) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Pane ownership does not match its dock region");
        }
        if (record.state.returnAnchor.has_value()) {
            const auto& anchor = *record.state.returnAnchor;
            if (!SplitDirectionValid(anchor.splitDirection) ||
                !PlacementRelativeValid(anchor.placement) || !std::isfinite(anchor.splitRatio) ||
                !IsValidEditorDockReturnAnchor(anchor) ||
                anchor.workspace != record.state.workspace ||
                anchor.region != definition.get().region) {
                return PersistenceError<void>(ErrorCode::InvalidData,
                                              "Pane return anchor crosses its region contract");
            }
        }
    }

    if (document.activeWorkspace.has_value() && !workspaces.contains(*document.activeWorkspace)) {
        return PersistenceError<void>(ErrorCode::InvalidData, "Active workspace does not exist");
    }
    if (document.activePane.has_value()) {
        const auto active = std::ranges::find_if(document.panes, [&](const auto& pane) {
            return pane.state.id == *document.activePane;
        });
        if (active == document.panes.end() || !active->state.open) {
            return PersistenceError<void>(ErrorCode::InvalidData,
                                          "Active pane must exist and be open");
        }
    }
    return Result<void>::Ok();
}

auto CaptureEditorWorkspaceLayout(EditorWorkspaceLayoutDocument product,
                                  std::span<const EditorDockHostCaptureSource> dockHosts)
    -> Result<EditorWorkspaceLayoutBundle> {
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(product));
    const auto expected = ExpectedDockHosts(product);
    if (dockHosts.size() != expected.size()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Workspace capture requires every dock region host");
    }
    EditorWorkspaceLayoutBundle bundle{.product = std::move(product)};
    std::unordered_set<dgui::DguiDockHostId> captured;
    for (const auto& source : dockHosts) {
        const bool capturesNative = source.mode == EditorDockHostCaptureMode::NativeSnapshot;
        const bool productOnly = source.mode == EditorDockHostCaptureMode::ProductOnly;
        if (!source.dockHost.IsValid() || (!capturesNative && !productOnly) ||
            capturesNative != (source.runtime != nullptr) ||
            !std::ranges::binary_search(expected, source.dockHost) ||
            !captured.insert(source.dockHost).second) {
            return PersistenceError<EditorWorkspaceLayoutBundle>(
                ErrorCode::InvalidData, "Workspace capture source is invalid or duplicated");
        }
        std::optional<dgui::DguiScopedDockLayoutBlob> blob;
        if (capturesNative) {
            DUCT_TRY_ASSIGN(blob, source.runtime->CaptureLayout(source.dockHost));
        }
        bundle.dockHosts.push_back({.dockHost = source.dockHost, .blob = std::move(blob)});
    }
    std::ranges::sort(bundle.dockHosts, {},
                      [](const auto& record) { return record.dockHost.Value(); });
    DUCT_TRY(ValidateBundleHostSet(bundle));
    return Result<EditorWorkspaceLayoutBundle>::Ok(std::move(bundle));
}

auto PrepareEditorWorkspaceLayoutRestore(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<EditorWorkspaceLayoutRestorePlan> {
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(bundle.product));
    DUCT_TRY(ValidateBundleHostSet(bundle));
    const auto lookup = BuildLookup(bundle.product);
    EditorWorkspaceLayoutRestorePlan plan{.product = bundle.product,
                                          .diagnostics = bundle.diagnostics};
    for (const auto& record : bundle.dockHosts) {
        EditorDockHostRestoreDecision decision{.dockHost = record.dockHost};
        if (record.blob.has_value()) {
            const auto stable = lookup.dockStableIds.find(record.dockHost);
            const auto valid = dgui::ValidateDguiScopedDockLayoutBlob(*record.blob);
            if (valid.IsOk() && stable != lookup.dockStableIds.end() &&
                record.blob->hostStableId == stable->second) {
                decision.mode = EditorDockHostRestoreMode::NativeBlob;
                decision.blob = record.blob;
            } else {
                decision.diagnostic = "Native layout for host " +
                                      std::to_string(record.dockHost.Value()) +
                                      " is invalid; using deterministic preset";
            }
        }
        if (!decision.diagnostic.empty()) {
            plan.diagnostics.push_back(decision.diagnostic);
        }
        plan.dockHosts.push_back(std::move(decision));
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
            ErrorCode::InvalidState, "Window placement recovery requires a display");
    }
    for (const auto& display : displays) {
        if (!display.id.IsValid() || display.usableBounds.width == 0 ||
            display.usableBounds.height == 0 || !std::isfinite(display.dpiScale) ||
            display.dpiScale <= 0.0F) {
            return PersistenceError<EditorResolvedWindowPlacement>(
                ErrorCode::InvalidData, "Window placement received invalid display state");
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
    EditorResolvedWindowPlacement result{.logicalPlacement = placement,
                                         .display = selected->id,
                                         .dpiScale = selected->dpiScale,
                                         .recovered = !exactSource || clamped || dpiChanged};
    if (!exactSource) {
        result.diagnostic = "Persisted monitor is unavailable; selected a current display";
    }
    if (clamped) {
        result.diagnostic += result.diagnostic.empty() ? "" : "; ";
        result.diagnostic += "window placement was clamped to the usable work area";
    }
    if (dpiChanged) {
        result.diagnostic += result.diagnostic.empty() ? "" : "; ";
        result.diagnostic += "window DPI changed and current per-monitor DPI was selected";
    }
    return Result<EditorResolvedWindowPlacement>::Ok(std::move(result));
}

auto SerializeEditorWorkspaceLayout(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<std::string> {
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(bundle.product));
    DUCT_TRY(ValidateSerializableDockHosts(bundle));
    std::ostringstream out;
    out << kMagic << ' ' << EditorWorkspaceLayoutDocument::kSchemaVersion << '\n';
    out << "hosts " << bundle.product.hosts.size() << '\n';
    for (const auto& host : bundle.product.hosts) {
        out << "host " << host.id.Value() << ' ' << static_cast<unsigned>(host.kind) << ' '
            << EncodeToken(host.stableId) << ' '
            << (host.dockHost.has_value() ? host.dockHost->Value() : 0) << ' '
            << EncodeToken(host.dockHostStableId) << ' ' << (host.placement.has_value() ? 1 : 0);
        if (host.placement.has_value()) {
            WriteWindowPlacement(out, *host.placement);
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
            << ' ' << EncodeToken(workspace.stableId) << ' '
            << (workspace.shellState.contextDeckOpen ? 1 : 0) << ' '
            << (workspace.shellState.utilitiesOpen ? 1 : 0) << ' '
            << FormatFloat(workspace.shellState.panelWidthLogical) << ' '
            << FormatFloat(workspace.shellState.utilityHeightLogical) << ' '
            << workspace.dockRegions.size();
        WriteDocumentBinding(out, workspace.documentBinding);
        out << '\n';
        for (const auto& region : workspace.dockRegions) {
            out << "region " << static_cast<unsigned>(region.region) << ' '
                << region.dockHost.Value() << ' ' << EncodeToken(region.dockHostStableId) << ' '
                << EncodeToken(region.presetId) << '\n';
        }
    }
    out << "panes " << bundle.product.panes.size() << '\n';
    for (const auto& record : bundle.product.panes) {
        const auto& pane = record.state;
        out << "pane " << EncodeToken(record.stableId) << ' ' << pane.id.Value() << ' '
            << static_cast<unsigned>(pane.kind) << ' ' << static_cast<unsigned>(pane.workspaceKind)
            << ' ' << pane.workspace.Value() << ' ' << pane.dockPane.Value() << ' '
            << (pane.windowHost.has_value() ? pane.windowHost->Value() : 0) << ' '
            << (pane.dockHost.has_value() ? pane.dockHost->Value() : 0) << ' '
            << (pane.open ? 1 : 0) << ' ' << (pane.returnAnchor.has_value() ? 1 : 0);
        if (pane.returnAnchor.has_value()) {
            const auto& anchor = *pane.returnAnchor;
            out << ' ' << anchor.workspace.Value() << ' ' << static_cast<unsigned>(anchor.region)
                << ' ' << (anchor.sibling.has_value() ? anchor.sibling->Value() : 0) << ' '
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
    for (const auto& host : bundle.dockHosts) {
        out << "dock_host " << host.dockHost.Value() << ' ' << (host.blob.has_value() ? 1 : 0);
        if (host.blob.has_value()) {
            out << ' ' << host.blob->schemaVersion << ' ' << EncodeToken(host.blob->hostStableId)
                << ' ' << EncodeToken(host.blob->nativePayload);
        }
        out << '\n';
    }
    out << "end\n";
    return Result<std::string>::Ok(out.str());
}

auto DeserializeEditorWorkspaceLayout(std::string_view text)
    -> Result<EditorWorkspaceLayoutBundle> {
    if (text.empty() || text.size() > kMaximumFileBytes) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(ErrorCode::InvalidData,
                                                             "Workspace file size is invalid");
    }
    {
        std::istringstream header{std::string(text)};
        std::string magic;
        std::uint32_t schema = 0;
        if (!(header >> magic >> schema) || magic != kMagic) {
            return PersistenceError<EditorWorkspaceLayoutBundle>(
                ErrorCode::InvalidData, "Workspace layout signature is invalid");
        }
        if (schema == 1) {
            return detail::DecodeAndMigrateEditorWorkspaceLayoutV1(text);
        }
        if (schema != 2 && schema != EditorWorkspaceLayoutDocument::kSchemaVersion) {
            return PersistenceError<EditorWorkspaceLayoutBundle>(
                ErrorCode::SchemaVersionMismatch, "Workspace layout schema is unsupported");
        }
    }

    TokenReader reader(text);
    DUCT_TRY(reader.Expect(kMagic));
    DUCT_TRY_ASSIGN(auto schema, ReadInteger<std::uint32_t>(reader, "schema"));
    EditorWorkspaceLayoutBundle bundle;
    bundle.product.schemaVersion = EditorWorkspaceLayoutDocument::kSchemaVersion;

    DUCT_TRY(reader.Expect("hosts"));
    DUCT_TRY_ASSIGN(auto hostCount, ReadCount(reader, "host count"));
    for (std::size_t index = 0; index < hostCount; ++index) {
        DUCT_TRY(reader.Expect("host"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "host id"));
        DUCT_TRY_ASSIGN(auto kind, ReadEnum(reader, EditorWindowHostKind::Tool, "host kind"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "host stable id"));
        DUCT_TRY_ASSIGN(auto dockId, ReadInteger<std::uint64_t>(reader, "tool dock id"));
        DUCT_TRY_ASSIGN(auto dockStableId, ReadEncoded(reader, "tool dock stable id"));
        DUCT_TRY_ASSIGN(auto hasPlacement, ReadBool(reader, "placement presence"));
        EditorWindowHostRecord host{
            .id = EditorWindowHostId{id},
            .kind = kind,
            .stableId = std::move(stableId),
            .dockHost = dockId == 0 ? std::nullopt : std::optional{dgui::DguiDockHostId{dockId}},
            .dockHostStableId = std::move(dockStableId)};
        if (hasPlacement) {
            DUCT_TRY_ASSIGN(host.placement, ReadWindowPlacement(reader));
        }
        bundle.product.hosts.push_back(std::move(host));
    }

    DUCT_TRY(reader.Expect("workspace_hosts"));
    DUCT_TRY_ASSIGN(auto workspaceHostCount, ReadCount(reader, "workspace host count"));
    for (std::size_t index = 0; index < workspaceHostCount; ++index) {
        DUCT_TRY(reader.Expect("workspace_host"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "workspace host id"));
        DUCT_TRY_ASSIGN(auto window, ReadInteger<std::uint64_t>(reader, "workspace window"));
        DUCT_TRY_ASSIGN(auto primary, ReadBool(reader, "workspace host primary"));
        DUCT_TRY_ASSIGN(auto active, ReadInteger<std::uint64_t>(reader, "active workspace"));
        DUCT_TRY_ASSIGN(auto tabCount, ReadCount(reader, "workspace tab count"));
        EditorWorkspaceHostState host{
            .id = EditorWorkspaceHostId{id},
            .windowHost = EditorWindowHostId{window},
            .activeTab =
                active == 0 ? std::nullopt : std::optional{EditorWorkspaceInstanceId{active}},
            .primary = primary};
        for (std::size_t tab = 0; tab < tabCount; ++tab) {
            DUCT_TRY_ASSIGN(auto workspace,
                            ReadInteger<std::uint64_t>(reader, "ordered workspace"));
            host.orderedTabs.push_back(EditorWorkspaceInstanceId{workspace});
        }
        bundle.product.workspaceRuntime.hosts.push_back(std::move(host));
    }

    DUCT_TRY(reader.Expect("workspaces"));
    DUCT_TRY_ASSIGN(auto workspaceCount, ReadCount(reader, "workspace count"));
    for (std::size_t index = 0; index < workspaceCount; ++index) {
        DUCT_TRY(reader.Expect("workspace"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "workspace id"));
        DUCT_TRY_ASSIGN(auto kind,
                        ReadEnum(reader, EditorWorkspaceKind::Profiler, "workspace kind"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "workspace stable id"));
        DUCT_TRY_ASSIGN(auto contextDeckOpen, ReadBool(reader, "context deck open"));
        DUCT_TRY_ASSIGN(auto utilitiesOpen, ReadBool(reader, "utilities open"));
        DUCT_TRY_ASSIGN(auto panelWidth, ReadFloat(reader, "panel width"));
        DUCT_TRY_ASSIGN(auto utilityHeight, ReadFloat(reader, "utility height"));
        DUCT_TRY_ASSIGN(auto regionCount, ReadCount(reader, "region count"));
        DUCT_TRY_ASSIGN(auto document, ReadDocumentBinding(reader));
        EditorWorkspaceRecord workspace{
            .id = EditorWorkspaceInstanceId{id},
            .kind = kind,
            .stableId = std::move(stableId),
            .shellState = {.contextDeckOpen = contextDeckOpen,
                           .utilitiesOpen = utilitiesOpen,
                           .panelWidthLogical = panelWidth,
                           .utilityHeightLogical = utilityHeight},
            .documentBinding = std::move(document),
        };
        for (std::size_t regionIndex = 0; regionIndex < regionCount; ++regionIndex) {
            DUCT_TRY(reader.Expect("region"));
            DUCT_TRY_ASSIGN(auto region,
                            ReadEnum(reader, EditorDockRegion::Utilities, "dock region"));
            DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "region host"));
            DUCT_TRY_ASSIGN(auto dockStableId, ReadEncoded(reader, "region stable id"));
            DUCT_TRY_ASSIGN(auto presetId, ReadEncoded(reader, "region preset id"));
            workspace.dockRegions.push_back({.region = region,
                                             .dockHost = dgui::DguiDockHostId{dockHost},
                                             .dockHostStableId = std::move(dockStableId),
                                             .presetId = std::move(presetId)});
        }
        bundle.product.workspaces.push_back(std::move(workspace));
    }

    DUCT_TRY(reader.Expect("panes"));
    DUCT_TRY_ASSIGN(auto paneCount, ReadCount(reader, "pane count"));
    for (std::size_t index = 0; index < paneCount; ++index) {
        DUCT_TRY(reader.Expect("pane"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "pane stable id"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "pane id"));
        DUCT_TRY_ASSIGN(auto kind, ReadEnum(reader, EditorPaneKind::FrameInspector, "pane kind"));
        DUCT_TRY_ASSIGN(auto workspaceKind,
                        ReadEnum(reader, EditorWorkspaceKind::Profiler, "pane workspace kind"));
        DUCT_TRY_ASSIGN(auto workspace, ReadInteger<std::uint64_t>(reader, "pane workspace"));
        DUCT_TRY_ASSIGN(auto dockPane, ReadInteger<std::uint64_t>(reader, "dock pane"));
        DUCT_TRY_ASSIGN(auto windowHost, ReadInteger<std::uint64_t>(reader, "pane window"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "pane dock host"));
        DUCT_TRY_ASSIGN(auto open, ReadBool(reader, "pane open"));
        DUCT_TRY_ASSIGN(auto hasAnchor, ReadBool(reader, "anchor presence"));
        EditorPaneInstanceState pane{
            .id = EditorPaneInstanceId{id},
            .kind = kind,
            .workspaceKind = workspaceKind,
            .workspace = EditorWorkspaceInstanceId{workspace},
            .dockPane = dgui::DguiDockPaneId{dockPane},
            .windowHost =
                windowHost == 0 ? std::nullopt : std::optional{EditorWindowHostId{windowHost}},
            .dockHost =
                dockHost == 0 ? std::nullopt : std::optional{dgui::DguiDockHostId{dockHost}},
            .open = open,
        };
        if (hasAnchor) {
            DUCT_TRY_ASSIGN(auto anchorWorkspace,
                            ReadInteger<std::uint64_t>(reader, "anchor workspace"));
            DUCT_TRY_ASSIGN(auto region,
                            ReadEnum(reader, EditorDockRegion::Utilities, "anchor region"));
            if (schema == 2) {
                DUCT_TRY_ASSIGN(auto legacyParent,
                                ReadInteger<std::uint64_t>(reader, "legacy anchor node"));
                static_cast<void>(legacyParent);
            }
            DUCT_TRY_ASSIGN(auto sibling, ReadInteger<std::uint64_t>(reader, "anchor sibling"));
            DUCT_TRY_ASSIGN(auto split,
                            ReadEnum(reader, EditorDockSplitDirection::Vertical, "anchor split"));
            DUCT_TRY_ASSIGN(auto placement, ReadEnum(reader, EditorDockPlacementRelative::After,
                                                     "anchor placement"));
            DUCT_TRY_ASSIGN(auto ratio, ReadFloat(reader, "anchor ratio"));
            DUCT_TRY_ASSIGN(auto tabIndex, ReadInteger<std::size_t>(reader, "anchor tab index"));
            if (schema != 2 || sibling != 0) {
                pane.returnAnchor = EditorDockReturnAnchor{
                    .workspace = EditorWorkspaceInstanceId{anchorWorkspace},
                    .region = region,
                    .sibling =
                        sibling == 0 ? std::nullopt : std::optional{EditorPaneInstanceId{sibling}},
                    .splitDirection = split,
                    .placement = placement,
                    .splitRatio = ratio,
                    .tabIndex = tabIndex,
                };
            } else {
                bundle.diagnostics.push_back(
                    "Cleared schema v2 return anchor without a stable sibling for pane " +
                    stableId);
            }
        }
        bundle.product.panes.push_back({.stableId = std::move(stableId), .state = pane});
    }

    DUCT_TRY(reader.Expect("active"));
    DUCT_TRY_ASSIGN(auto activeWorkspace, ReadInteger<std::uint64_t>(reader, "active workspace"));
    DUCT_TRY_ASSIGN(auto activePane, ReadInteger<std::uint64_t>(reader, "active pane"));
    if (activeWorkspace != 0) {
        bundle.product.activeWorkspace = EditorWorkspaceInstanceId{activeWorkspace};
    }
    if (activePane != 0) {
        bundle.product.activePane = EditorPaneInstanceId{activePane};
    }

    DUCT_TRY(reader.Expect("dock_hosts"));
    DUCT_TRY_ASSIGN(auto dockHostCount, ReadCount(reader, "dock host count"));
    for (std::size_t index = 0; index < dockHostCount; ++index) {
        DUCT_TRY(reader.Expect("dock_host"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "dock host"));
        DUCT_TRY_ASSIGN(auto hasBlob, ReadBool(reader, "dock blob presence"));
        EditorDockHostLayoutRecord record{.dockHost = dgui::DguiDockHostId{dockHost}};
        if (hasBlob) {
            DUCT_TRY_ASSIGN(auto blobSchema, ReadInteger<std::uint32_t>(reader, "blob schema"));
            DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "blob stable id"));
            DUCT_TRY_ASSIGN(auto payload, ReadEncoded(reader, "blob payload"));
            record.blob = dgui::DguiScopedDockLayoutBlob{.schemaVersion = blobSchema,
                                                         .hostStableId = std::move(stableId),
                                                         .nativePayload = std::move(payload)};
        }
        bundle.dockHosts.push_back(std::move(record));
    }
    DUCT_TRY(reader.Expect("end"));
    if (reader.HasTrailingToken()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::InvalidData, "Workspace layout contains trailing data");
    }
    if (schema == 2) {
        bundle.diagnostics.push_back(
            "Migrated editor workspace layout from schema v2 to schema v3");
    }
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(bundle.product));
    DUCT_TRY(ValidateBundleHostSet(bundle));
    return Result<EditorWorkspaceLayoutBundle>::Ok(std::move(bundle));
}

auto SaveEditorWorkspaceLayoutAtomic(const EditorWorkspaceLayoutBundle& bundle,
                                     const std::filesystem::path& path) -> Result<void> {
    if (path.empty()) {
        return PersistenceError<void>(ErrorCode::InvalidPath, "Workspace layout path is empty");
    }
    DUCT_TRY_ASSIGN(auto serialized, SerializeEditorWorkspaceLayout(bundle));
    return io::WriteTextFileAtomic(path, serialized, "SaveEditorWorkspaceLayoutAtomic");
}

auto LoadEditorWorkspaceLayout(const std::filesystem::path& path)
    -> Result<EditorWorkspaceLayoutBundle> {
    if (path.empty()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(ErrorCode::InvalidPath,
                                                             "Workspace layout path is empty");
    }
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        const auto code = sizeError == std::errc::no_such_file_or_directory
                              ? ErrorCode::FileNotFound
                              : ErrorCode::PlatformFailure;
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            code, "Cannot read workspace layout: " + path.generic_string());
    }
    if (size == 0 || size > kMaximumFileBytes ||
        size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(ErrorCode::InvalidData,
                                                             "Workspace file size is invalid");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::PermissionDenied, "Cannot open workspace layout: " + path.generic_string());
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    input.read(text.data(), static_cast<std::streamsize>(size));
    if (!input || input.gcount() != static_cast<std::streamsize>(size)) {
        return PersistenceError<EditorWorkspaceLayoutBundle>(
            ErrorCode::PlatformFailure,
            "Cannot completely read workspace layout: " + path.generic_string());
    }
    return DeserializeEditorWorkspaceLayout(text);
}

} // namespace duct::editor
