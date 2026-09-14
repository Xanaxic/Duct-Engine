#include "engine/ui/dgui/dgui_scoped_dock_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/internal/dgui_scoped_dock_layout_internal.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::dgui {

namespace {

constexpr std::string_view kMagic = "duct.dgui.scoped-dock-layout";
constexpr std::string_view kVersion = "version=1";
constexpr std::string_view kRootPrefix = "root=";
constexpr std::string_view kNodePrefix = "node=";
constexpr std::string_view kPanePrefix = "pane=";
constexpr std::string_view kIniSizePrefix = "ini_size=";
constexpr std::string_view kDockingHeader = "[Docking][Data]";
constexpr std::string_view kWindowPrefix = "[Window][";

[[nodiscard]] auto HasReservedStableIdCharacter(std::string_view value) noexcept -> bool {
    return value.find('|') != std::string_view::npos ||
           value.find('\r') != std::string_view::npos ||
           value.find('\n') != std::string_view::npos || value.find('\0') != std::string_view::npos;
}

template <typename T>
[[nodiscard]] auto ParseUnsigned(std::string_view value, std::string_view field) -> Result<T> {
    if (value.empty()) {
        return Result<T>::Err(ErrorCode::InvalidData,
                              "DGUI scoped dock layout has an empty " + std::string(field),
                              ErrorSubsystem::Editor);
    }
    T parsed{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (error != std::errc{} || end != value.data() + value.size()) {
        return Result<T>::Err(ErrorCode::InvalidData,
                              "DGUI scoped dock layout has an invalid " + std::string(field),
                              ErrorSubsystem::Editor);
    }
    return Result<T>::Ok(parsed);
}

[[nodiscard]] auto ParseHexNativeId(std::string_view line, std::string_view key)
    -> std::optional<std::uint32_t> {
    const auto begin = line.find(key);
    if (begin == std::string_view::npos) {
        return std::nullopt;
    }
    const auto valueBegin = begin + key.size();
    auto valueEnd = valueBegin;
    while (valueEnd < line.size()) {
        const char value = line[valueEnd];
        const bool hexadecimal = (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') ||
                                 (value >= 'A' && value <= 'F');
        if (!hexadecimal) {
            break;
        }
        ++valueEnd;
    }
    if (valueEnd == valueBegin) {
        return std::nullopt;
    }
    std::uint32_t parsed = 0;
    const auto [end, error] =
        std::from_chars(line.data() + valueBegin, line.data() + valueEnd, parsed, 16);
    if (error != std::errc{} || end != line.data() + valueEnd) {
        return std::nullopt;
    }
    return parsed;
}

struct IniSection {
    std::string_view heading;
    std::string_view content;
};

[[nodiscard]] auto SplitIniSections(std::string_view ini) -> Result<std::vector<IniSection>> {
    std::vector<IniSection> sections;
    std::size_t cursor = 0;
    while (cursor < ini.size()) {
        while (cursor < ini.size() && (ini[cursor] == '\n' || ini[cursor] == '\r')) {
            ++cursor;
        }
        if (cursor == ini.size()) {
            break;
        }
        if (ini[cursor] != '[') {
            return Result<std::vector<IniSection>>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock capture found content outside a native settings section",
                ErrorSubsystem::Editor);
        }
        const auto headingEnd = ini.find('\n', cursor);
        if (headingEnd == std::string_view::npos) {
            return Result<std::vector<IniSection>>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock capture found a native settings section without a body",
                ErrorSubsystem::Editor);
        }
        auto heading = ini.substr(cursor, headingEnd - cursor);
        if (!heading.empty() && heading.back() == '\r') {
            heading.remove_suffix(1);
        }
        const auto next = ini.find("\n[", headingEnd);
        const auto sectionEnd = next == std::string_view::npos ? ini.size() : next + 1;
        sections.push_back(
            IniSection{.heading = heading, .content = ini.substr(cursor, sectionEnd - cursor)});
        cursor = sectionEnd;
    }
    return Result<std::vector<IniSection>>::Ok(std::move(sections));
}

[[nodiscard]] auto IsRequestedWindow(std::string_view heading,
                                     std::span<const detail::ScopedDockNativePaneBinding> panes)
    -> bool {
    if (!heading.starts_with(kWindowPrefix) || !heading.ends_with(']')) {
        return false;
    }
    const auto name =
        heading.substr(kWindowPrefix.size(), heading.size() - kWindowPrefix.size() - 1);
    for (const auto& pane : panes) {
        if (name == pane.stableWindowId) {
            return true;
        }
    }
    return false;
}

struct DockLine {
    std::string_view source;
    std::uint32_t id = 0;
    std::optional<std::uint32_t> parent;
};

[[nodiscard]] auto FilterDockingSection(std::string_view section, std::uint32_t root)
    -> Result<std::string> {
    const auto firstLineEnd = section.find('\n');
    if (firstLineEnd == std::string_view::npos ||
        section.substr(0, firstLineEnd) != kDockingHeader) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "DGUI scoped dock capture has an invalid docking header",
                                        ErrorSubsystem::Editor);
    }

    std::vector<DockLine> lines;
    std::size_t cursor = firstLineEnd + 1;
    while (cursor < section.size()) {
        const auto lineEnd = section.find('\n', cursor);
        const auto end = lineEnd == std::string_view::npos ? section.size() : lineEnd;
        auto line = section.substr(cursor, end - cursor);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (!line.empty()) {
            const auto id = ParseHexNativeId(line, "ID=0x");
            if (!id.has_value() || *id == 0) {
                return Result<std::string>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock capture found a malformed native dock node",
                    ErrorSubsystem::Editor);
            }
            lines.push_back(
                DockLine{.source = line, .id = *id, .parent = ParseHexNativeId(line, "Parent=0x")});
        }
        cursor = lineEnd == std::string_view::npos ? section.size() : lineEnd + 1;
    }

    std::unordered_set<std::uint32_t> selected{root};
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& line : lines) {
            if (line.parent.has_value() && selected.contains(*line.parent) &&
                selected.insert(line.id).second) {
                changed = true;
            }
        }
    }
    const auto rootLine = std::ranges::find(lines, root, &DockLine::id);
    if (rootLine == lines.end() || rootLine->parent.has_value()) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData,
            "DGUI scoped dock capture cannot find an independent requested dock host root",
            ErrorSubsystem::Editor);
    }

    std::ostringstream filtered;
    filtered << kDockingHeader << '\n';
    for (const auto& line : lines) {
        if (selected.contains(line.id)) {
            filtered << line.source << '\n';
        }
    }
    filtered << '\n';
    return Result<std::string>::Ok(filtered.str());
}

[[nodiscard]] auto CaptureFilteredIni(const detail::ScopedDockLayoutCaptureDesc& desc)
    -> Result<std::string> {
    std::size_t size = 0;
    const char* native = ImGui::SaveIniSettingsToMemory(&size);
    if (native == nullptr || size == 0) {
        return Result<std::string>::Err(ErrorCode::InvalidState,
                                        "DGUI scoped dock capture has no native settings",
                                        ErrorSubsystem::Editor);
    }
    auto sections = SplitIniSections(std::string_view{native, size});
    if (sections.IsErr()) {
        return Result<std::string>::Err(std::move(sections).TakeError());
    }

    std::ostringstream filtered;
    bool foundDocking = false;
    for (const auto& section : sections.Unwrap()) {
        if (IsRequestedWindow(section.heading, desc.panes)) {
            filtered << section.content;
            if (!section.content.ends_with('\n')) {
                filtered << '\n';
            }
            continue;
        }
        if (section.heading == kDockingHeader) {
            auto docking = FilterDockingSection(section.content, desc.nativeRoot);
            if (docking.IsErr()) {
                return Result<std::string>::Err(std::move(docking).TakeError());
            }
            filtered << docking.Unwrap();
            foundDocking = true;
        }
    }
    if (!foundDocking) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "DGUI scoped dock capture found no docking section",
                                        ErrorSubsystem::Editor);
    }
    return Result<std::string>::Ok(filtered.str());
}

struct DecodedLayout {
    std::uint32_t root = 0;
    std::vector<detail::ScopedDockNativeNodeBinding> nodes;
    std::vector<detail::ScopedDockNativePaneBinding> panes;
    std::string_view ini;
};

[[nodiscard]] auto CollectNativeDockIds(std::string_view ini)
    -> Result<std::unordered_set<std::uint32_t>> {
    auto sections = SplitIniSections(ini);
    if (sections.IsErr()) {
        return Result<std::unordered_set<std::uint32_t>>::Err(std::move(sections).TakeError());
    }
    std::unordered_set<std::uint32_t> ids;
    bool foundDocking = false;
    for (const auto& section : sections.Unwrap()) {
        if (section.heading != kDockingHeader) {
            continue;
        }
        if (foundDocking) {
            return Result<std::unordered_set<std::uint32_t>>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock layout contains multiple docking sections",
                ErrorSubsystem::Editor);
        }
        foundDocking = true;
        const auto firstLineEnd = section.content.find('\n');
        std::size_t cursor =
            firstLineEnd == std::string_view::npos ? section.content.size() : firstLineEnd + 1;
        while (cursor < section.content.size()) {
            const auto lineEnd = section.content.find('\n', cursor);
            const auto end = lineEnd == std::string_view::npos ? section.content.size() : lineEnd;
            auto line = section.content.substr(cursor, end - cursor);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            if (!line.empty()) {
                const auto id = ParseHexNativeId(line, "ID=0x");
                if (!id.has_value() || *id == 0 || !ids.insert(*id).second) {
                    return Result<std::unordered_set<std::uint32_t>>::Err(
                        ErrorCode::InvalidData,
                        "DGUI scoped dock layout contains an invalid native dock node",
                        ErrorSubsystem::Editor);
                }
            }
            cursor = lineEnd == std::string_view::npos ? section.content.size() : lineEnd + 1;
        }
    }
    if (!foundDocking || ids.empty()) {
        return Result<std::unordered_set<std::uint32_t>>::Err(
            ErrorCode::InvalidData, "DGUI scoped dock layout has no docking payload",
            ErrorSubsystem::Editor);
    }
    return Result<std::unordered_set<std::uint32_t>>::Ok(std::move(ids));
}

[[nodiscard]] auto DecodePayload(const ScopedDockLayoutBlob& blob) -> Result<DecodedLayout> {
    if (blob.schemaVersion != ScopedDockLayoutBlob::kSchemaVersion) {
        return Result<DecodedLayout>::Err(ErrorCode::SchemaVersionMismatch,
                                          "DGUI scoped dock layout schema is unsupported",
                                          ErrorSubsystem::Editor);
    }
    if (blob.hostStableId.empty() || HasReservedStableIdCharacter(blob.hostStableId)) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout host identity is invalid",
                                          ErrorSubsystem::Editor);
    }
    if (blob.nativePayload.empty() || blob.nativePayload.find('\0') != std::string::npos) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout native payload is invalid",
                                          ErrorSubsystem::Editor);
    }

    DecodedLayout decoded;
    std::unordered_set<std::uint32_t> nativeNodes;
    std::unordered_set<DockSemanticNodeId> semanticNodes;
    std::unordered_set<DockPaneId> paneIds;
    std::unordered_set<std::string> paneStableIds;
    std::size_t cursor = 0;
    const auto nextLine = [&]() -> std::optional<std::string_view> {
        if (cursor >= blob.nativePayload.size()) {
            return std::nullopt;
        }
        const auto end = blob.nativePayload.find('\n', cursor);
        if (end == std::string::npos) {
            return std::nullopt;
        }
        auto line = std::string_view{blob.nativePayload}.substr(cursor, end - cursor);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        cursor = end + 1;
        return line;
    };

    const auto magic = nextLine();
    const auto version = nextLine();
    const auto rootLine = nextLine();
    if (!magic.has_value() || *magic != kMagic || !version.has_value() || *version != kVersion ||
        !rootLine.has_value() || !rootLine->starts_with(kRootPrefix)) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout envelope is malformed",
                                          ErrorSubsystem::Editor);
    }
    auto root = ParseUnsigned<std::uint32_t>(rootLine->substr(kRootPrefix.size()), "root");
    if (root.IsErr() || root.Unwrap() == 0) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout root is invalid",
                                          ErrorSubsystem::Editor);
    }
    decoded.root = root.Unwrap();

    for (;;) {
        const auto line = nextLine();
        if (!line.has_value()) {
            return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                              "DGUI scoped dock layout is missing native data",
                                              ErrorSubsystem::Editor);
        }
        if (line->starts_with(kNodePrefix)) {
            const auto separator = line->find('|', kNodePrefix.size());
            if (separator == std::string_view::npos) {
                return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                                  "DGUI scoped dock node binding is malformed",
                                                  ErrorSubsystem::Editor);
            }
            auto nativeNode = ParseUnsigned<std::uint32_t>(
                line->substr(kNodePrefix.size(), separator - kNodePrefix.size()), "native node");
            auto semanticNode =
                ParseUnsigned<std::uint64_t>(line->substr(separator + 1), "semantic node");
            if (nativeNode.IsErr() || semanticNode.IsErr() || nativeNode.Unwrap() == 0 ||
                semanticNode.Unwrap() == 0 || !nativeNodes.insert(nativeNode.Unwrap()).second ||
                !semanticNodes.insert(DockSemanticNodeId{semanticNode.Unwrap()}).second) {
                return Result<DecodedLayout>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock node bindings are invalid or duplicated",
                    ErrorSubsystem::Editor);
            }
            decoded.nodes.push_back({.nativeNode = nativeNode.Unwrap(),
                                     .semanticNode = DockSemanticNodeId{semanticNode.Unwrap()}});
            continue;
        }
        if (line->starts_with(kPanePrefix)) {
            const auto separator = line->find('|', kPanePrefix.size());
            if (separator == std::string_view::npos) {
                return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                                  "DGUI scoped dock pane binding is malformed",
                                                  ErrorSubsystem::Editor);
            }
            auto pane = ParseUnsigned<std::uint64_t>(
                line->substr(kPanePrefix.size(), separator - kPanePrefix.size()), "pane");
            const auto stableId = line->substr(separator + 1);
            if (pane.IsErr() || pane.Unwrap() == 0 || stableId.empty() ||
                HasReservedStableIdCharacter(stableId) ||
                !paneIds.insert(DockPaneId{pane.Unwrap()}).second ||
                !paneStableIds.insert(std::string(stableId)).second) {
                return Result<DecodedLayout>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock pane bindings are invalid or duplicated",
                    ErrorSubsystem::Editor);
            }
            decoded.panes.push_back(
                {.pane = DockPaneId{pane.Unwrap()}, .stableWindowId = std::string(stableId)});
            continue;
        }
        if (!line->starts_with(kIniSizePrefix)) {
            return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                              "DGUI scoped dock layout has an unknown field",
                                              ErrorSubsystem::Editor);
        }
        auto iniSize = ParseUnsigned<std::size_t>(line->substr(kIniSizePrefix.size()), "INI size");
        if (iniSize.IsErr() || iniSize.Unwrap() == 0 ||
            iniSize.Unwrap() != blob.nativePayload.size() - cursor) {
            return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                              "DGUI scoped dock layout INI length is invalid",
                                              ErrorSubsystem::Editor);
        }
        decoded.ini = std::string_view{blob.nativePayload}.substr(cursor, iniSize.Unwrap());
        break;
    }

    if (!nativeNodes.contains(decoded.root) ||
        decoded.ini.find(kDockingHeader) == std::string_view::npos) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout root metadata is incomplete",
                                          ErrorSubsystem::Editor);
    }
    auto sections = SplitIniSections(decoded.ini);
    if (sections.IsErr()) {
        return Result<DecodedLayout>::Err(std::move(sections).TakeError());
    }
    bool foundDocking = false;
    std::unordered_set<std::string_view> nativePaneWindows;
    for (const auto& section : sections.Unwrap()) {
        if (section.heading.starts_with(kWindowPrefix) && section.heading.ends_with(']')) {
            const auto name = section.heading.substr(
                kWindowPrefix.size(), section.heading.size() - kWindowPrefix.size() - 1);
            const auto pane = std::ranges::find(
                decoded.panes, name, &detail::ScopedDockNativePaneBinding::stableWindowId);
            if (pane == decoded.panes.end() || !nativePaneWindows.insert(name).second) {
                return Result<DecodedLayout>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock layout contains an unbound or duplicated pane window",
                    ErrorSubsystem::Editor);
            }
            continue;
        }
        if (section.heading != kDockingHeader) {
            return Result<DecodedLayout>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock layout contains an unsupported native settings section",
                ErrorSubsystem::Editor);
        }
        if (foundDocking) {
            return Result<DecodedLayout>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock layout contains multiple docking sections",
                ErrorSubsystem::Editor);
        }
        auto filtered = FilterDockingSection(section.content, decoded.root);
        if (filtered.IsErr()) {
            return Result<DecodedLayout>::Err(std::move(filtered).TakeError());
        }
        foundDocking = true;
    }
    if (!foundDocking) {
        return Result<DecodedLayout>::Err(ErrorCode::InvalidData,
                                          "DGUI scoped dock layout has no docking payload",
                                          ErrorSubsystem::Editor);
    }
    auto payloadNodes = CollectNativeDockIds(decoded.ini);
    if (payloadNodes.IsErr()) {
        return Result<DecodedLayout>::Err(std::move(payloadNodes).TakeError());
    }
    if (payloadNodes.Unwrap() != nativeNodes) {
        return Result<DecodedLayout>::Err(
            ErrorCode::InvalidData,
            "DGUI scoped dock layout metadata does not match its native subtree",
            ErrorSubsystem::Editor);
    }
    return Result<DecodedLayout>::Ok(std::move(decoded));
}

} // namespace

auto ValidateScopedDockLayoutBlob(const ScopedDockLayoutBlob& blob) -> Result<void> {
    auto decoded = DecodePayload(blob);
    if (decoded.IsErr()) {
        return Result<void>::Err(std::move(decoded).TakeError());
    }
    return Result<void>::Ok();
}

namespace detail {

auto CaptureScopedDockLayout(const ScopedDockLayoutCaptureDesc& desc)
    -> Result<ScopedDockLayoutBlob> {
    if (ImGui::GetCurrentContext() == nullptr ||
        (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<ScopedDockLayoutBlob>::Err(
            ErrorCode::InvalidState,
            "DGUI scoped dock capture requires an active native docking context",
            ErrorSubsystem::Editor);
    }
    if (desc.hostStableId.empty() || HasReservedStableIdCharacter(desc.hostStableId) ||
        desc.nativeRoot == 0 || desc.nodes.empty()) {
        return Result<ScopedDockLayoutBlob>::Err(
            ErrorCode::InvalidData,
            "DGUI scoped dock capture requires a valid host and native node mapping",
            ErrorSubsystem::Editor);
    }
    std::unordered_set<std::uint32_t> nativeNodes;
    std::unordered_set<DockSemanticNodeId> semanticNodes;
    for (const auto& node : desc.nodes) {
        if (node.nativeNode == 0 || !node.semanticNode.IsValid() ||
            !nativeNodes.insert(node.nativeNode).second ||
            !semanticNodes.insert(node.semanticNode).second) {
            return Result<ScopedDockLayoutBlob>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock capture node mappings are invalid or duplicated",
                ErrorSubsystem::Editor);
        }
    }
    if (!nativeNodes.contains(desc.nativeRoot)) {
        return Result<ScopedDockLayoutBlob>::Err(
            ErrorCode::InvalidData,
            "DGUI scoped dock capture root is absent from the native node mapping",
            ErrorSubsystem::Editor);
    }
    std::unordered_set<DockPaneId> paneIds;
    std::unordered_set<std::string_view> paneStableIds;
    for (const auto& pane : desc.panes) {
        if (!pane.pane.IsValid() || pane.stableWindowId.empty() ||
            HasReservedStableIdCharacter(pane.stableWindowId) ||
            !paneIds.insert(pane.pane).second ||
            !paneStableIds.insert(pane.stableWindowId).second) {
            return Result<ScopedDockLayoutBlob>::Err(
                ErrorCode::InvalidData,
                "DGUI scoped dock capture pane mappings are invalid or duplicated",
                ErrorSubsystem::Editor);
        }
    }

    auto ini = CaptureFilteredIni(desc);
    if (ini.IsErr()) {
        return Result<ScopedDockLayoutBlob>::Err(std::move(ini).TakeError());
    }
    std::ostringstream payload;
    payload << kMagic << '\n' << kVersion << '\n' << kRootPrefix << desc.nativeRoot << '\n';
    for (const auto& node : desc.nodes) {
        payload << kNodePrefix << node.nativeNode << '|' << node.semanticNode.Value() << '\n';
    }
    for (const auto& pane : desc.panes) {
        payload << kPanePrefix << pane.pane.Value() << '|' << pane.stableWindowId << '\n';
    }
    payload << kIniSizePrefix << ini.Unwrap().size() << '\n' << ini.Unwrap();
    ScopedDockLayoutBlob blob{.hostStableId = std::string(desc.hostStableId),
                              .nativePayload = payload.str()};
    auto valid = ValidateScopedDockLayoutBlob(blob);
    if (valid.IsErr()) {
        return Result<ScopedDockLayoutBlob>::Err(std::move(valid).TakeError());
    }
    return Result<ScopedDockLayoutBlob>::Ok(std::move(blob));
}

auto RestoreScopedDockLayout(const ScopedDockLayoutBlob& blob)
    -> Result<ScopedDockLayoutRestoreState> {
    auto decoded = DecodePayload(blob);
    if (decoded.IsErr()) {
        return Result<ScopedDockLayoutRestoreState>::Err(std::move(decoded).TakeError());
    }
    const auto& state = decoded.Unwrap();
    return Result<ScopedDockLayoutRestoreState>::Ok({.nativeRoot = state.root,
                                                     .nodes = state.nodes,
                                                     .panes = state.panes,
                                                     .nativeIni = std::string(state.ini)});
}

auto ApplyScopedDockLayouts(std::span<const ScopedDockLayoutRestoreState* const> states)
    -> Result<void> {
    if (ImGui::GetCurrentContext() == nullptr ||
        (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "DGUI scoped dock restore requires an active native docking context",
            ErrorSubsystem::Editor);
    }
    if (states.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI scoped dock restore state is incomplete",
                                 ErrorSubsystem::Editor);
    }

    std::unordered_set<std::uint32_t> nativeNodes;
    std::unordered_set<std::string> paneWindows;
    std::ostringstream windowPayload;
    std::ostringstream dockingPayload;
    dockingPayload << kDockingHeader << '\n';
    for (const auto* state : states) {
        if (state == nullptr || state->nativeRoot == 0 || state->nativeIni.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI scoped dock restore state is incomplete",
                                     ErrorSubsystem::Editor);
        }
        for (const auto& node : state->nodes) {
            if (node.nativeNode == 0 || !nativeNodes.insert(node.nativeNode).second) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock restore states contain overlapping native nodes",
                    ErrorSubsystem::Editor);
            }
        }

        auto sections = SplitIniSections(state->nativeIni);
        if (sections.IsErr()) {
            return Result<void>::Err(std::move(sections).TakeError());
        }
        bool foundDocking = false;
        for (const auto& section : sections.Unwrap()) {
            if (section.heading.starts_with(kWindowPrefix)) {
                if (!paneWindows.insert(std::string(section.heading)).second) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "DGUI scoped dock restore states contain duplicated pane windows",
                        ErrorSubsystem::Editor);
                }
                windowPayload << section.content;
                if (!section.content.ends_with('\n')) {
                    windowPayload << '\n';
                }
                continue;
            }
            if (section.heading != kDockingHeader || foundDocking) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "DGUI scoped dock restore state contains unsupported native settings",
                    ErrorSubsystem::Editor);
            }
            const auto body = section.content.find('\n');
            if (body == std::string_view::npos) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DGUI scoped dock restore state has no docking body",
                                         ErrorSubsystem::Editor);
            }
            dockingPayload << section.content.substr(body + 1);
            if (!section.content.ends_with('\n')) {
                dockingPayload << '\n';
            }
            foundDocking = true;
        }
        if (!foundDocking || !nativeNodes.contains(state->nativeRoot)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI scoped dock restore state is incomplete",
                                     ErrorSubsystem::Editor);
        }
    }
    dockingPayload << '\n';
    const std::string mergedIni = windowPayload.str() + dockingPayload.str();
    ImGui::LoadIniSettingsFromMemory(mergedIni.data(), mergedIni.size());
    ImGui::DockContextRebuildNodes(ImGui::GetCurrentContext());
    for (const auto* state : states) {
        if (ImGui::DockBuilderGetNode(state->nativeRoot) == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI scoped dock restore has no native host root",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

} // namespace detail

} // namespace duct::dgui
