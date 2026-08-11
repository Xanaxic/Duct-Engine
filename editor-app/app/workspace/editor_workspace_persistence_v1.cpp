#include "editor_workspace_persistence_v1.h"

#include "editor_workspace_host_reducer.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/asset_id.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

namespace duct::editor::detail {

namespace {

constexpr std::string_view kMagic = "DUCT_EDITOR_WORKSPACE_LAYOUT";
constexpr std::size_t kMaximumRecordCount = 65'536;

template <typename T> [[nodiscard]] auto Invalid(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

class Reader final {
  public:
    explicit Reader(std::string_view text) : input_(std::string(text)) {}

    [[nodiscard]] auto Token(std::string_view field) -> Result<std::string> {
        std::string value;
        if (!(input_ >> value)) {
            return Invalid<std::string>("Schema v1 layout is missing " + std::string(field));
        }
        return Result<std::string>::Ok(std::move(value));
    }

    [[nodiscard]] auto Expect(std::string_view value) -> Result<void> {
        DUCT_TRY_ASSIGN(auto actual, Token(value));
        if (actual != value) {
            return Invalid<void>("Schema v1 layout expected '" + std::string(value) + "'");
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto HasTrailing() -> bool {
        std::string value;
        return static_cast<bool>(input_ >> value);
    }

  private:
    std::istringstream input_;
};

template <typename T>
[[nodiscard]] auto ReadInteger(Reader& reader, std::string_view field) -> Result<T> {
    DUCT_TRY_ASSIGN(auto text, reader.Token(field));
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return Invalid<T>("Schema v1 layout has invalid integer for " + std::string(field));
    }
    return Result<T>::Ok(value);
}

[[nodiscard]] auto ReadCount(Reader& reader, std::string_view field) -> Result<std::size_t> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<std::size_t>(reader, field));
    if (value > kMaximumRecordCount) {
        return Invalid<std::size_t>("Schema v1 layout record count exceeds its bound");
    }
    return Result<std::size_t>::Ok(value);
}

[[nodiscard]] auto ReadBool(Reader& reader, std::string_view field) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<unsigned>(reader, field));
    if (value > 1U) {
        return Invalid<bool>("Schema v1 layout boolean must be zero or one");
    }
    return Result<bool>::Ok(value != 0U);
}

[[nodiscard]] auto ReadFloat(Reader& reader, std::string_view field) -> Result<float> {
    DUCT_TRY_ASSIGN(auto text, reader.Token(field));
    float value = 0.0F;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
        return Invalid<float>("Schema v1 layout has invalid float for " + std::string(field));
    }
    return Result<float>::Ok(value);
}

[[nodiscard]] auto Nibble(char value) noexcept -> std::optional<unsigned> {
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

[[nodiscard]] auto ReadEncoded(Reader& reader, std::string_view field) -> Result<std::string> {
    DUCT_TRY_ASSIGN(auto encoded, reader.Token(field));
    if (encoded == "-") {
        return Result<std::string>::Ok({});
    }
    if (encoded.empty() || encoded.size() % 2 != 0) {
        return Invalid<std::string>("Schema v1 layout has invalid encoding for " +
                                    std::string(field));
    }
    std::string value;
    value.reserve(encoded.size() / 2);
    for (std::size_t index = 0; index < encoded.size(); index += 2) {
        const auto high = Nibble(encoded[index]);
        const auto low = Nibble(encoded[index + 1]);
        if (!high.has_value() || !low.has_value()) {
            return Invalid<std::string>("Schema v1 layout has invalid encoding for " +
                                        std::string(field));
        }
        value.push_back(static_cast<char>((*high << 4U) | *low));
    }
    return Result<std::string>::Ok(std::move(value));
}

template <typename Enum>
[[nodiscard]] auto ReadEnum(Reader& reader, Enum maximum, std::string_view field) -> Result<Enum> {
    DUCT_TRY_ASSIGN(auto value, ReadInteger<std::uint32_t>(reader, field));
    if (value > static_cast<std::uint32_t>(maximum)) {
        return Invalid<Enum>("Schema v1 layout has unsupported enum for " + std::string(field));
    }
    return Result<Enum>::Ok(static_cast<Enum>(value));
}

enum class DocumentIdentityKind : std::uint8_t {
    None,
    Asset,
    ProjectRelativePath,
    ExternalPath,
};

[[nodiscard]] auto ReadDocument(Reader& reader)
    -> Result<std::optional<editor_framework::EditorDocumentId>> {
    DUCT_TRY_ASSIGN(auto kind,
                    ReadEnum(reader, DocumentIdentityKind::ExternalPath, "document identity"));
    DUCT_TRY_ASSIGN(auto type, ReadEnum(reader, editor_framework::EditorDocumentType::Timeline,
                                        "document type"));
    DUCT_TRY_ASSIGN(auto data, ReadEncoded(reader, "document data"));
    if (kind == DocumentIdentityKind::None) {
        if (!data.empty()) {
            return Invalid<std::optional<editor_framework::EditorDocumentId>>(
                "Schema v1 empty document binding contains data");
        }
        return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::nullopt);
    }
    editor_framework::EditorDocumentId result;
    if (kind == DocumentIdentityKind::Asset) {
        DUCT_TRY_ASSIGN(auto asset, core::ParseAssetId(data));
        result = editor_framework::EditorDocumentId::FromAsset(type, asset);
    } else if (kind == DocumentIdentityKind::ProjectRelativePath) {
        result = editor_framework::EditorDocumentId::FromRelativePath(type, data);
    } else {
        result = editor_framework::EditorDocumentId::FromExternalPath(type, data);
    }
    DUCT_TRY(result.Validate());
    return Result<std::optional<editor_framework::EditorDocumentId>>::Ok(std::move(result));
}

[[nodiscard]] auto ReadPlacement(Reader& reader) -> Result<EditorPersistedWindowPlacement> {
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
    if (width == 0 || height == 0 || sourceWidth == 0 || sourceHeight == 0 || dpi <= 0.0F) {
        return Invalid<EditorPersistedWindowPlacement>("Schema v1 window placement is invalid");
    }
    return Result<EditorPersistedWindowPlacement>::Ok({
        .logicalPlacement =
            {.x = x, .y = y, .width = width, .height = height, .maximized = maximized},
        .sourceUsableBounds =
            {.x = sourceX, .y = sourceY, .width = sourceWidth, .height = sourceHeight},
        .sourceDpiScale = dpi,
    });
}

struct V1Workspace {
    EditorWorkspaceInstanceId id;
    EditorWorkspaceKind kind = EditorWorkspaceKind::Scene;
    std::string stableId;
    dgui::DguiDockHostId dockHost;
    std::string dockHostStableId;
    std::string presetId;
    std::optional<editor_framework::EditorDocumentId> document;
};

struct V1Pane {
    std::string stableId;
    EditorPaneInstanceId id;
    std::uint32_t kind = 0;
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    EditorWorkspaceInstanceId workspace;
    dgui::DguiDockPaneId dockPane;
    std::optional<EditorWindowHostId> windowHost;
    std::optional<dgui::DguiDockHostId> dockHost;
    bool open = true;
    bool toolboxExpanded = true;
    bool hadReturnAnchor = false;
};

struct V1Document {
    std::vector<EditorWindowHostRecord> hosts;
    EditorWorkspaceRuntimeState workspaceRuntime;
    std::vector<V1Workspace> workspaces;
    std::vector<V1Pane> panes;
    std::optional<EditorWorkspaceInstanceId> activeWorkspace;
    std::optional<EditorPaneInstanceId> activePane;
    std::vector<EditorDockHostLayoutRecord> dockHosts;
};

[[nodiscard]] auto Decode(Reader& reader) -> Result<V1Document> {
    DUCT_TRY(reader.Expect(kMagic));
    DUCT_TRY_ASSIGN(auto schema, ReadInteger<std::uint32_t>(reader, "schema"));
    if (schema != 1) {
        return Invalid<V1Document>("Schema v1 decoder received another schema");
    }
    V1Document document;

    DUCT_TRY(reader.Expect("hosts"));
    DUCT_TRY_ASSIGN(auto hostCount, ReadCount(reader, "host count"));
    for (std::size_t index = 0; index < hostCount; ++index) {
        DUCT_TRY(reader.Expect("host"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "host id"));
        DUCT_TRY_ASSIGN(auto kind, ReadEnum(reader, EditorWindowHostKind::Tool, "host kind"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "host stable id"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "tool dock host"));
        DUCT_TRY_ASSIGN(auto dockStableId, ReadEncoded(reader, "tool dock stable id"));
        DUCT_TRY_ASSIGN(auto hasPlacement, ReadBool(reader, "placement presence"));
        EditorWindowHostRecord host{
            .id = EditorWindowHostId{id},
            .kind = kind,
            .stableId = std::move(stableId),
            .dockHost =
                dockHost == 0 ? std::nullopt : std::optional{dgui::DguiDockHostId{dockHost}},
            .dockHostStableId = std::move(dockStableId),
        };
        if (hasPlacement) {
            DUCT_TRY_ASSIGN(host.placement, ReadPlacement(reader));
        }
        document.hosts.push_back(std::move(host));
    }

    DUCT_TRY(reader.Expect("workspace_hosts"));
    DUCT_TRY_ASSIGN(auto workspaceHostCount, ReadCount(reader, "workspace host count"));
    for (std::size_t index = 0; index < workspaceHostCount; ++index) {
        DUCT_TRY(reader.Expect("workspace_host"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "workspace host id"));
        DUCT_TRY_ASSIGN(auto windowHost, ReadInteger<std::uint64_t>(reader, "window host id"));
        DUCT_TRY_ASSIGN(auto primary, ReadBool(reader, "primary host"));
        DUCT_TRY_ASSIGN(auto activeTab, ReadInteger<std::uint64_t>(reader, "active tab"));
        DUCT_TRY_ASSIGN(auto tabCount, ReadCount(reader, "tab count"));
        EditorWorkspaceHostState host{
            .id = EditorWorkspaceHostId{id},
            .windowHost = EditorWindowHostId{windowHost},
            .activeTab =
                activeTab == 0 ? std::nullopt : std::optional{EditorWorkspaceInstanceId{activeTab}},
            .primary = primary,
        };
        for (std::size_t tab = 0; tab < tabCount; ++tab) {
            DUCT_TRY_ASSIGN(auto workspace, ReadInteger<std::uint64_t>(reader, "workspace tab"));
            host.orderedTabs.push_back(EditorWorkspaceInstanceId{workspace});
        }
        document.workspaceRuntime.hosts.push_back(std::move(host));
    }

    DUCT_TRY(reader.Expect("workspaces"));
    DUCT_TRY_ASSIGN(auto workspaceCount, ReadCount(reader, "workspace count"));
    for (std::size_t index = 0; index < workspaceCount; ++index) {
        DUCT_TRY(reader.Expect("workspace"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "workspace id"));
        DUCT_TRY_ASSIGN(auto kind,
                        ReadEnum(reader, EditorWorkspaceKind::Profiler, "workspace kind"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "workspace stable id"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "workspace dock host"));
        DUCT_TRY_ASSIGN(auto dockStableId, ReadEncoded(reader, "workspace dock stable id"));
        DUCT_TRY_ASSIGN(auto presetId, ReadEncoded(reader, "workspace preset"));
        DUCT_TRY_ASSIGN(auto binding, ReadDocument(reader));
        document.workspaces.push_back({.id = EditorWorkspaceInstanceId{id},
                                       .kind = kind,
                                       .stableId = std::move(stableId),
                                       .dockHost = dgui::DguiDockHostId{dockHost},
                                       .dockHostStableId = std::move(dockStableId),
                                       .presetId = std::move(presetId),
                                       .document = std::move(binding)});
    }

    DUCT_TRY(reader.Expect("panes"));
    DUCT_TRY_ASSIGN(auto paneCount, ReadCount(reader, "pane count"));
    for (std::size_t index = 0; index < paneCount; ++index) {
        DUCT_TRY(reader.Expect("pane"));
        V1Pane pane;
        DUCT_TRY_ASSIGN(pane.stableId, ReadEncoded(reader, "pane stable id"));
        DUCT_TRY_ASSIGN(auto id, ReadInteger<std::uint64_t>(reader, "pane id"));
        pane.id = EditorPaneInstanceId{id};
        DUCT_TRY_ASSIGN(pane.kind, ReadInteger<std::uint32_t>(reader, "pane kind"));
        DUCT_TRY_ASSIGN(pane.workspaceKind,
                        ReadEnum(reader, EditorWorkspaceKind::Profiler, "pane workspace kind"));
        DUCT_TRY_ASSIGN(auto workspace, ReadInteger<std::uint64_t>(reader, "pane workspace"));
        pane.workspace = EditorWorkspaceInstanceId{workspace};
        DUCT_TRY_ASSIGN(auto dockPane, ReadInteger<std::uint64_t>(reader, "dock pane"));
        pane.dockPane = dgui::DguiDockPaneId{dockPane};
        DUCT_TRY_ASSIGN(auto windowHost, ReadInteger<std::uint64_t>(reader, "pane window"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "pane dock host"));
        pane.windowHost =
            windowHost == 0 ? std::nullopt : std::optional{EditorWindowHostId{windowHost}};
        pane.dockHost =
            dockHost == 0 ? std::nullopt : std::optional{dgui::DguiDockHostId{dockHost}};
        DUCT_TRY_ASSIGN(pane.open, ReadBool(reader, "pane open"));
        DUCT_TRY_ASSIGN(pane.toolboxExpanded, ReadBool(reader, "toolbox expanded"));
        DUCT_TRY_ASSIGN(pane.hadReturnAnchor, ReadBool(reader, "return anchor presence"));
        if (pane.hadReturnAnchor) {
            DUCT_TRY_ASSIGN(auto anchorWorkspace,
                            ReadInteger<std::uint64_t>(reader, "anchor workspace"));
            DUCT_TRY_ASSIGN(auto parent, ReadInteger<std::uint64_t>(reader, "anchor parent"));
            DUCT_TRY_ASSIGN(auto sibling, ReadInteger<std::uint64_t>(reader, "anchor sibling"));
            DUCT_TRY_ASSIGN(auto split, ReadInteger<std::uint32_t>(reader, "anchor split"));
            DUCT_TRY_ASSIGN(auto placement, ReadInteger<std::uint32_t>(reader, "anchor placement"));
            DUCT_TRY_ASSIGN(auto ratio, ReadFloat(reader, "anchor ratio"));
            DUCT_TRY_ASSIGN(auto tab, ReadInteger<std::size_t>(reader, "anchor tab"));
            static_cast<void>(sibling);
            static_cast<void>(tab);
            if (anchorWorkspace == 0 || parent == 0 || split > 2 || placement > 2 ||
                ratio <= 0.0F || ratio >= 1.0F) {
                return Invalid<V1Document>("Schema v1 pane return anchor is invalid");
            }
        }
        document.panes.push_back(std::move(pane));
    }

    DUCT_TRY(reader.Expect("active"));
    DUCT_TRY_ASSIGN(auto activeWorkspace, ReadInteger<std::uint64_t>(reader, "active workspace"));
    DUCT_TRY_ASSIGN(auto activePane, ReadInteger<std::uint64_t>(reader, "active pane"));
    if (activeWorkspace != 0) {
        document.activeWorkspace = EditorWorkspaceInstanceId{activeWorkspace};
    }
    if (activePane != 0) {
        document.activePane = EditorPaneInstanceId{activePane};
    }

    DUCT_TRY(reader.Expect("dock_hosts"));
    DUCT_TRY_ASSIGN(auto dockHostCount, ReadCount(reader, "dock host count"));
    for (std::size_t index = 0; index < dockHostCount; ++index) {
        DUCT_TRY(reader.Expect("dock_host"));
        DUCT_TRY_ASSIGN(auto dockHost, ReadInteger<std::uint64_t>(reader, "dock host"));
        DUCT_TRY_ASSIGN(auto schemaVersion, ReadInteger<std::uint32_t>(reader, "blob schema"));
        DUCT_TRY_ASSIGN(auto stableId, ReadEncoded(reader, "blob stable id"));
        DUCT_TRY_ASSIGN(auto payload, ReadEncoded(reader, "blob payload"));
        document.dockHosts.push_back({
            .dockHost = dgui::DguiDockHostId{dockHost},
            .blob = dgui::DguiScopedDockLayoutBlob{.schemaVersion = schemaVersion,
                                                   .hostStableId = std::move(stableId),
                                                   .nativePayload = std::move(payload)},
        });
    }
    DUCT_TRY(reader.Expect("end"));
    if (reader.HasTrailing()) {
        return Invalid<V1Document>("Schema v1 layout contains trailing data");
    }
    return Result<V1Document>::Ok(std::move(document));
}

[[nodiscard]] auto Validate(const V1Document& document) -> Result<void> {
    if (document.hosts.empty() || document.workspaces.empty() || document.panes.empty()) {
        return Invalid<void>("Schema v1 layout is incomplete");
    }
    DUCT_TRY(ValidateEditorWorkspaceRuntimeState(document.workspaceRuntime));
    std::unordered_map<EditorWindowHostId, const EditorWindowHostRecord*> hosts;
    std::unordered_set<std::string> hostStableIds;
    std::size_t primaryCount = 0;
    for (const auto& host : document.hosts) {
        if (!host.id.IsValid() || host.stableId.empty() || !hosts.emplace(host.id, &host).second ||
            !hostStableIds.insert(host.stableId).second) {
            return Invalid<void>("Schema v1 window host identity is invalid or duplicated");
        }
        primaryCount += host.kind == EditorWindowHostKind::PrimaryEditor ? 1U : 0U;
    }
    if (primaryCount != 1) {
        return Invalid<void>("Schema v1 layout requires one primary editor host");
    }

    std::unordered_map<EditorWorkspaceInstanceId, const V1Workspace*> workspaces;
    std::unordered_map<dgui::DguiDockHostId, std::string_view> expectedDockHosts;
    for (const auto& workspace : document.workspaces) {
        if (!workspace.id.IsValid() || workspace.stableId.empty() ||
            !workspace.dockHost.IsValid() || workspace.dockHostStableId.empty() ||
            workspace.presetId.empty() || !workspaces.emplace(workspace.id, &workspace).second ||
            !expectedDockHosts.emplace(workspace.dockHost, workspace.dockHostStableId).second) {
            return Invalid<void>("Schema v1 workspace identity is invalid or duplicated");
        }
    }
    for (const auto& host : document.hosts) {
        if (host.kind == EditorWindowHostKind::Tool) {
            if (!host.dockHost.has_value() || host.dockHostStableId.empty() ||
                !expectedDockHosts.emplace(*host.dockHost, host.dockHostStableId).second) {
                return Invalid<void>("Schema v1 tool host identity is invalid or duplicated");
            }
        }
    }
    std::unordered_set<EditorWorkspaceInstanceId> owned;
    for (const auto& host : document.workspaceRuntime.hosts) {
        if (!hosts.contains(host.windowHost)) {
            return Invalid<void>("Schema v1 workspace host references an unknown window host");
        }
        for (const auto workspace : host.orderedTabs) {
            if (!workspaces.contains(workspace) || !owned.insert(workspace).second) {
                return Invalid<void>("Schema v1 workspace ownership is invalid");
            }
        }
    }
    if (owned.size() != workspaces.size()) {
        return Invalid<void>("Schema v1 workspace ownership is incomplete");
    }

    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::unordered_set<std::string> paneStableIds;
    for (const auto& pane : document.panes) {
        const auto workspace = workspaces.find(pane.workspace);
        if (!pane.id.IsValid() || !pane.dockPane.IsValid() || pane.stableId.empty() ||
            pane.kind > 20 || workspace == workspaces.end() ||
            pane.workspaceKind != workspace->second->kind || !paneIds.insert(pane.id).second ||
            !dockPaneIds.insert(pane.dockPane).second ||
            !paneStableIds.insert(pane.stableId).second ||
            pane.open != pane.windowHost.has_value() || pane.open != pane.dockHost.has_value()) {
            return Invalid<void>("Schema v1 pane identity or ownership is invalid");
        }
    }
    if (document.activeWorkspace.has_value() && !workspaces.contains(*document.activeWorkspace)) {
        return Invalid<void>("Schema v1 active workspace does not exist");
    }
    if (document.activePane.has_value() && !paneIds.contains(*document.activePane)) {
        return Invalid<void>("Schema v1 active pane does not exist");
    }
    if (document.dockHosts.size() != expectedDockHosts.size()) {
        return Invalid<void>("Schema v1 native dock host set is incomplete");
    }
    std::unordered_set<dgui::DguiDockHostId> dockLayouts;
    for (const auto& record : document.dockHosts) {
        const auto expected = expectedDockHosts.find(record.dockHost);
        if (expected == expectedDockHosts.end() || !dockLayouts.insert(record.dockHost).second ||
            !record.blob.has_value() || record.blob->hostStableId != expected->second) {
            return Invalid<void>("Schema v1 native dock host set is invalid");
        }
        DUCT_TRY(dgui::ValidateDguiScopedDockLayoutBlob(*record.blob));
    }
    return Result<void>::Ok();
}

[[nodiscard]] constexpr auto RegionName(EditorDockRegion region) noexcept -> std::string_view {
    switch (region) {
    case EditorDockRegion::Documents:
        return "documents";
    case EditorDockRegion::Panels:
        return "panels";
    case EditorDockRegion::Utilities:
        return "utilities";
    }
    return "invalid";
}

[[nodiscard]] auto RegionHostId(EditorWorkspaceInstanceId workspace, EditorDockRegion region)
    -> Result<dgui::DguiDockHostId> {
    if (workspace.Value() > (std::numeric_limits<std::uint64_t>::max() >> 2U)) {
        return Invalid<dgui::DguiDockHostId>(
            "Schema v1 workspace ID cannot be mapped to deterministic region hosts");
    }
    const auto value = (workspace.Value() << 2U) | (static_cast<std::uint64_t>(region) + 1U);
    return Result<dgui::DguiDockHostId>::Ok(dgui::DguiDockHostId{value});
}

[[nodiscard]] auto Migrate(V1Document source) -> Result<EditorWorkspaceLayoutBundle> {
    const auto primaryRuntime =
        std::ranges::find(source.workspaceRuntime.hosts, true, &EditorWorkspaceHostState::primary);
    if (primaryRuntime == source.workspaceRuntime.hosts.end()) {
        return Invalid<EditorWorkspaceLayoutBundle>("Schema v1 primary workspace host is missing");
    }
    const auto primaryWindow =
        std::ranges::find(source.hosts, primaryRuntime->windowHost, &EditorWindowHostRecord::id);
    if (primaryWindow == source.hosts.end() ||
        primaryWindow->kind != EditorWindowHostKind::PrimaryEditor) {
        return Invalid<EditorWorkspaceLayoutBundle>(
            "Schema v1 primary workspace host does not use the primary window");
    }

    EditorWorkspaceLayoutBundle result;
    result.product.hosts.push_back(*primaryWindow);
    result.product.workspaceRuntime.hosts.push_back({.id = primaryRuntime->id,
                                                     .windowHost = primaryRuntime->windowHost,
                                                     .orderedTabs = primaryRuntime->orderedTabs,
                                                     .activeTab = primaryRuntime->activeTab,
                                                     .primary = true});
    auto& primary = result.product.workspaceRuntime.hosts.front();
    for (const auto& workspace : source.workspaces) {
        if (std::ranges::find(primary.orderedTabs, workspace.id) == primary.orderedTabs.end()) {
            primary.orderedTabs.push_back(workspace.id);
        }
    }
    if (primary.orderedTabs.empty()) {
        primary.activeTab.reset();
    } else if (!primary.activeTab.has_value() ||
               std::ranges::find(primary.orderedTabs, *primary.activeTab) ==
                   primary.orderedTabs.end()) {
        primary.activeTab = primary.orderedTabs.front();
    }

    DUCT_TRY_ASSIGN(auto catalog, EditorPaneCatalog::CreateBuiltIn());
    std::unordered_map<EditorWorkspaceInstanceId, std::size_t> workspaces;
    for (auto& sourceWorkspace : source.workspaces) {
        EditorWorkspaceRecord workspace{.id = sourceWorkspace.id,
                                        .kind = sourceWorkspace.kind,
                                        .stableId = std::move(sourceWorkspace.stableId),
                                        .documentBinding = std::move(sourceWorkspace.document)};
        for (const auto region :
             {EditorDockRegion::Documents, EditorDockRegion::Panels, EditorDockRegion::Utilities}) {
            DUCT_TRY_ASSIGN(auto host, RegionHostId(workspace.id, region));
            const std::string suffix{RegionName(region)};
            workspace.dockRegions.push_back({
                .region = region,
                .dockHost = host,
                .dockHostStableId = workspace.stableId + "." + suffix,
                .presetId = "builtin." + suffix + ".v2",
            });
            result.dockHosts.push_back({.dockHost = host, .blob = std::nullopt});
        }
        result.product.workspaces.push_back(std::move(workspace));
        workspaces.emplace(result.product.workspaces.back().id,
                           result.product.workspaces.size() - 1U);
    }

    std::unordered_map<EditorWorkspaceInstanceId, const V1Pane*> toolboxes;
    bool clearedAnchors = false;
    for (const auto& pane : source.panes) {
        if (pane.kind == 0) {
            if (!toolboxes.emplace(pane.workspace, &pane).second) {
                return Invalid<EditorWorkspaceLayoutBundle>(
                    "Schema v1 contains duplicate Toolbox panes in one workspace");
            }
            continue;
        }
        const auto kind = static_cast<EditorPaneKind>(pane.kind - 1U);
        DUCT_TRY_ASSIGN(auto definition, catalog.Definition(kind));
        auto& workspace = result.product.workspaces[workspaces.at(pane.workspace)];
        const auto region = std::ranges::find(workspace.dockRegions, definition.get().region,
                                              &EditorWorkspaceDockRegionRecord::region);
        if (region == workspace.dockRegions.end()) {
            return Invalid<EditorWorkspaceLayoutBundle>(
                "Schema v1 pane migration cannot resolve its region host");
        }
        result.product.panes.push_back({
            .stableId = pane.stableId,
            .state = {.id = pane.id,
                      .kind = kind,
                      .workspaceKind = pane.workspaceKind,
                      .workspace = pane.workspace,
                      .dockPane = pane.dockPane,
                      .windowHost =
                          pane.open ? std::optional{primaryRuntime->windowHost} : std::nullopt,
                      .dockHost = pane.open ? std::optional{region->dockHost} : std::nullopt,
                      .returnAnchor = std::nullopt,
                      .open = pane.open},
        });
        clearedAnchors = clearedAnchors || pane.hadReturnAnchor;
    }
    for (auto& workspace : result.product.workspaces) {
        const auto toolbox = toolboxes.find(workspace.id);
        if (toolbox == toolboxes.end()) {
            workspace.shellState.contextDeckOpen = true;
            result.diagnostics.push_back("Schema v1 workspace " + workspace.stableId +
                                         " had no Toolbox; Context Deck defaulted open");
        } else {
            workspace.shellState.contextDeckOpen = toolbox->second->toolboxExpanded;
        }
    }

    result.product.activeWorkspace = source.activeWorkspace;
    if (source.activePane.has_value()) {
        const auto migrated = std::ranges::find_if(result.product.panes, [&](const auto& pane) {
            return pane.state.id == *source.activePane && pane.state.open;
        });
        if (migrated != result.product.panes.end()) {
            result.product.activePane = migrated->state.id;
        }
    }
    if (!result.product.activePane.has_value()) {
        const auto viewport = std::ranges::find_if(result.product.panes, [&](const auto& pane) {
            return pane.state.open && pane.state.kind == EditorPaneKind::SceneViewport &&
                   (!result.product.activeWorkspace.has_value() ||
                    pane.state.workspace == *result.product.activeWorkspace);
        });
        const auto firstOpen = std::ranges::find_if(
            result.product.panes, [](const auto& pane) { return pane.state.open; });
        const auto selected = viewport != result.product.panes.end() ? viewport : firstOpen;
        if (selected != result.product.panes.end()) {
            result.product.activePane = selected->state.id;
        }
    }

    result.diagnostics.push_back("Migrated editor workspace layout from schema v1 to schema v2");
    for (const auto& blob : source.dockHosts) {
        result.diagnostics.push_back("Discarded schema v1 native dock layout for host " +
                                     std::to_string(blob.dockHost.Value()) +
                                     " because region host boundaries changed");
    }
    if (source.workspaceRuntime.hosts.size() > 1 || source.hosts.size() > 1) {
        result.diagnostics.push_back(
            "Returned schema v1 auxiliary workspace and tool-host state to the primary window");
    }
    if (clearedAnchors) {
        result.diagnostics.push_back(
            "Cleared schema v1 return anchors and selected deterministic region presets");
    }

    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(result.product));
    return Result<EditorWorkspaceLayoutBundle>::Ok(std::move(result));
}

} // namespace

auto DecodeAndMigrateEditorWorkspaceLayoutV1(std::string_view text)
    -> Result<EditorWorkspaceLayoutBundle> {
    Reader reader(text);
    DUCT_TRY_ASSIGN(auto source, Decode(reader));
    DUCT_TRY(Validate(source));
    return Migrate(std::move(source));
}

} // namespace duct::editor::detail
