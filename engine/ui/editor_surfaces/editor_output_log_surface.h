#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_surfaces/editor_work_tray_style.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorOutputLogSeverity : std::uint8_t {
    Error,
    Warning,
    Info,
    Debug,
};

enum class EditorOutputLogEntryAction : std::uint8_t {
    None,
    OpenSource,
    LocateAsset,
};

struct EditorOutputLogChannelModel {
    std::string_view stableId;
    std::string_view label;
    bool allChannels = false;
};

struct EditorOutputLogEntryModel {
    std::string_view stableId;
    std::string_view time;
    EditorOutputLogSeverity severity = EditorOutputLogSeverity::Info;
    std::string_view channelId;
    std::string_view channelLabel;
    std::string_view message;
    std::string_view detail;
    EditorOutputLogEntryAction action = EditorOutputLogEntryAction::None;
};

struct EditorOutputLogCounts {
    std::size_t errors = 0;
    std::size_t warnings = 0;
    std::size_t messages = 0;
};

struct EditorOutputLogModel {
    std::span<const EditorOutputLogChannelModel> channels{};
    std::span<const EditorOutputLogEntryModel> entries{};
    std::string_view activeChannelId{};
    std::optional<EditorOutputLogSeverity> severity{};
    std::string_view search{};
    std::string_view expandedEntryId{};
    std::string_view openedEntryId{};
    EditorOutputLogCounts counts{};
    float scroll = 0.0F;
    bool paused = false;
    bool autoScroll = true;
    bool cleared = false;
};

struct EditorSetOutputLogChannelIntent {
    std::string stableId;
};
struct EditorSetOutputLogSeverityIntent {
    std::optional<EditorOutputLogSeverity> severity;
};
struct EditorSetOutputLogSearchIntent {
    std::string search;
};
struct EditorSetOutputLogPausedIntent {
    bool paused = false;
};
struct EditorSetOutputLogAutoScrollIntent {
    bool autoScroll = true;
};
struct EditorClearOutputLogIntent {};
struct EditorToggleOutputLogEntryIntent {
    std::string stableId;
};
struct EditorRequestOutputLogEntryActionIntent {
    std::string stableId;
    EditorOutputLogEntryAction action = EditorOutputLogEntryAction::None;
};
struct EditorSetOutputLogScrollIntent {
    float offset = 0.0F;
};

using EditorOutputLogIntent =
    std::variant<EditorSetOutputLogChannelIntent, EditorSetOutputLogSeverityIntent,
                 EditorSetOutputLogSearchIntent, EditorSetOutputLogPausedIntent,
                 EditorSetOutputLogAutoScrollIntent, EditorClearOutputLogIntent,
                 EditorToggleOutputLogEntryIntent, EditorRequestOutputLogEntryActionIntent,
                 EditorSetOutputLogScrollIntent>;

struct EditorOutputLogDesc {
    dgui::DguiRect rect{};
    EditorOutputLogModel model{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayStyle style{};
    EditorSurfaceAvailability availability{};
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
};

struct EditorOutputLogResult {
    std::vector<EditorOutputLogIntent> intents;
};

[[nodiscard]] auto IsValidEditorOutputLogSeverity(EditorOutputLogSeverity severity) noexcept
    -> bool;
[[nodiscard]] auto ValidateEditorOutputLogModel(const EditorOutputLogModel& model) -> Result<void>;

namespace detail {

inline constexpr float kOutputLogCollapsedRowHeight = 27.0F;
inline constexpr float kOutputLogExpandedRowHeight = 51.0F;

struct EditorOutputLogVisibleRowWindow {
    std::size_t first = 0;
    std::size_t last = 0;
};

[[nodiscard]] auto OutputLogSeverityControlLabel(EditorOutputLogSeverity severity,
                                                 const EditorOutputLogCounts& counts)
    -> std::string;
[[nodiscard]] auto OutputLogCollapsedMessage(std::string_view message) noexcept -> std::string_view;
[[nodiscard]] auto ResolveEditorOutputLogVisibleRowWindow(
    std::size_t filteredCount, std::optional<std::size_t> expandedIndex, float collapsedHeight,
    float expandedHeight, float scroll, float bodyHeight, std::size_t overscan = 1)
    -> EditorOutputLogVisibleRowWindow;

} // namespace detail

[[nodiscard]] auto DrawEditorOutputLog(dgui::DguiCanvas& canvas,
                                       const dgui::DguiContext& dguiContext,
                                       const EditorOutputLogDesc& desc)
    -> Result<EditorOutputLogResult>;

} // namespace duct::editor
