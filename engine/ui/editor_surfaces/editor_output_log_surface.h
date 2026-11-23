#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_surfaces/editor_work_tray_style.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class OutputLogSeverity : std::uint8_t {
    Error,
    Warning,
    Info,
    Debug,
};

using OutputLogSeverities = std::array<bool, 4>;
inline constexpr OutputLogSeverities kDefaultOutputLogSeverities{true, true, true, false};

enum class OutputLogEntryAction : std::uint8_t {
    None,
    OpenSource,
    LocateAsset,
};

struct OutputLogChannelModel {
    std::string_view stableId;
    std::string_view label;
    bool allChannels = false;
};

struct OutputLogEntryModel {
    std::string_view stableId;
    std::string_view time;
    OutputLogSeverity severity = OutputLogSeverity::Info;
    std::string_view channelId;
    std::string_view channelLabel;
    std::string_view message;
    std::string_view detail;
    OutputLogEntryAction action = OutputLogEntryAction::None;
    std::size_t repeatCount = 1;
};

struct OutputLogCounts {
    std::size_t errors = 0;
    std::size_t warnings = 0;
    std::size_t messages = 0;
    std::size_t infos = 0;
    std::size_t debug = 0;
};

struct OutputLogModel {
    std::span<const OutputLogChannelModel> channels{};
    std::span<const OutputLogEntryModel> entries{};
    std::string_view activeChannelId{};
    OutputLogSeverities severities = kDefaultOutputLogSeverities;
    std::string_view search{};
    std::string_view selectedEntryId{};
    std::string_view openedEntryId{};
    OutputLogCounts counts{};
    float scroll = 0.0F;
    bool paused = false;
    bool autoScroll = true;
    bool cleared = false;
    bool collapse = true;
    float detailScroll = 0.0F;
};

struct SetOutputLogChannelIntent {
    std::string stableId;
};
struct SetOutputLogSeverityIntent {
    OutputLogSeverity severity;
    bool enabled;
};
struct SetOutputLogCollapseIntent {
    bool collapse;
};
struct SetOutputLogSearchIntent {
    std::string search;
};
struct SetOutputLogPausedIntent {
    bool paused = false;
};
struct SetOutputLogAutoScrollIntent {
    bool autoScroll = true;
};
struct ClearOutputLogIntent {};
struct SelectOutputLogEntryIntent {
    std::string stableId;
};
enum class OutputLogCopy : std::uint8_t { Message, FullEntry, AllVisible };
struct CopyOutputLogIntent {
    OutputLogCopy kind;
    std::string stableId{};
};
struct RequestOutputLogEntryActionIntent {
    std::string stableId;
    OutputLogEntryAction action = OutputLogEntryAction::None;
};
struct SetOutputLogScrollIntent {
    float offset = 0.0F;
    bool detail = false;
};

using OutputLogIntent =
    std::variant<SetOutputLogChannelIntent, SetOutputLogSeverityIntent, SetOutputLogCollapseIntent,
                 SetOutputLogSearchIntent, SetOutputLogPausedIntent, SetOutputLogAutoScrollIntent,
                 ClearOutputLogIntent, SelectOutputLogEntryIntent, CopyOutputLogIntent,
                 RequestOutputLogEntryActionIntent, SetOutputLogScrollIntent>;

struct OutputLogDesc {
    dgui::Rect rect{};
    OutputLogModel model{};
    WorkTrayFonts fonts{};
    WorkTrayStyle style{};
    SurfaceAvailability availability{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct OutputLogResult {
    std::vector<OutputLogIntent> intents;
};

[[nodiscard]] auto IsValidOutputLogSeverity(OutputLogSeverity severity) noexcept -> bool;
[[nodiscard]] auto OutputLogSeverityLabel(OutputLogSeverity severity) noexcept -> std::string_view;
[[nodiscard]] auto ValidateOutputLogModel(const OutputLogModel& model) -> Result<void>;

namespace detail {

inline constexpr float kOutputLogRowHeight = 27.0F;

struct OutputLogVisibleRowWindow {
    std::size_t first = 0;
    std::size_t last = 0;
};

[[nodiscard]] auto OutputLogSeverityControlLabel(OutputLogSeverity severity,
                                                 const OutputLogCounts& counts) -> std::string;
[[nodiscard]] auto OutputLogCollapsedMessage(std::string_view message) noexcept -> std::string_view;
[[nodiscard]] auto ResolveOutputLogVisibleRowWindow(std::size_t filteredCount, float rowHeight,
                                                    float scroll, float bodyHeight,
                                                    std::size_t overscan = 1)
    -> OutputLogVisibleRowWindow;

} // namespace detail

[[nodiscard]] auto DrawOutputLog(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                 const OutputLogDesc& desc) -> Result<OutputLogResult>;

} // namespace duct::editor
