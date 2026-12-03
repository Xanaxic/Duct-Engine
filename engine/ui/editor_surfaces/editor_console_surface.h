#pragma once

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

enum class ConsolePaneScope : std::uint8_t { All, Editor, Scene, Render };
enum class ConsolePaneLevel : std::uint8_t { Info, Success, Warning, Error };
enum class ConsolePopupMode : std::uint8_t { Closed, Completion, Reverse };
enum class ConsoleKey : std::uint8_t { Enter, Tab, Right, Up, Down, Escape, Reverse };
enum class ConsoleRowAction : std::uint8_t {
    Run,
    Fill,
    CopyCommand,
    CopyOutput,
    CopyAll,
    Fold,
    Suggest
};

struct ConsoleTranscriptEntryModel {
    std::uint64_t id = 0;
    std::string_view command;
    std::string_view output;
    std::string_view time;
    std::string_view suggestion;
    ConsolePaneScope scope = ConsolePaneScope::Editor;
    ConsolePaneLevel level = ConsolePaneLevel::Info;
    double durationMs = 0;
    bool expanded = false;
    bool searchCollapsed = false;
};

struct ConsoleCandidateModel {
    std::string_view badge;
    std::string_view name;
    std::string_view signature;
    std::string_view description;
    std::span<const std::size_t> matchIndices;
};

struct ConsoleModel {
    std::span<const ConsoleTranscriptEntryModel> transcript;
    std::span<const ConsoleCandidateModel> candidates;
    ConsolePaneScope scope = ConsolePaneScope::All;
    std::string_view search;
    std::string_view draft;
    std::string_view ghost;
    std::string_view toast;
    float toastSeconds = 0.0F;
    float scroll = 0.0F;
    float horizontalScroll = 0.0F;
    std::uint64_t selectedId = 0;
    std::uint64_t horizontalRow = 0;
    ConsolePopupMode popup = ConsolePopupMode::Closed;
    std::size_t popupActive = 0;
    std::size_t popupFirst = 0;
    bool following = true;
    bool errorsOnly = false;
    bool wrap = true;
    bool focusInputRequested = false;
};

struct SetConsoleScopeIntent {
    ConsolePaneScope scope = ConsolePaneScope::All;
};
struct ClearConsoleIntent {};
struct ToggleConsoleErrorsIntent {};
struct SetConsoleWrapIntent {
    bool wrap = true;
};
struct SetConsoleSearchIntent {
    std::string search;
};
struct SetConsoleDraftIntent {
    std::string draft;
};
struct ConsoleKeyIntent {
    ConsoleKey key = ConsoleKey::Enter;
};
struct ExecuteConsoleCommandIntent {
    std::optional<std::string> command;
};
struct SetConsoleScrollIntent {
    float offset = 0;
    bool following = true;
};
struct SetConsoleHorizontalIntent {
    std::uint64_t id = 0;
    float offset = 0;
};
struct SelectConsoleEntryIntent {
    std::uint64_t id = 0;
};
struct ConsoleEntryActionIntent {
    std::uint64_t id = 0;
    ConsoleRowAction action;
    bool foldExpanded = false;
};
struct SelectConsoleCandidateIntent {
    std::size_t index = 0;
};
struct ScrollConsoleCandidatesIntent {
    std::size_t first = 0;
};
struct DismissConsolePopupIntent {};
struct AcknowledgeConsoleFocusIntent {};

using ConsoleIntent =
    std::variant<SetConsoleScopeIntent, ClearConsoleIntent, ToggleConsoleErrorsIntent,
                 SetConsoleWrapIntent, SetConsoleSearchIntent, SetConsoleDraftIntent,
                 ConsoleKeyIntent, ExecuteConsoleCommandIntent, SetConsoleScrollIntent,
                 SetConsoleHorizontalIntent, SelectConsoleEntryIntent, ConsoleEntryActionIntent,
                 SelectConsoleCandidateIntent, ScrollConsoleCandidatesIntent,
                 DismissConsolePopupIntent, AcknowledgeConsoleFocusIntent>;

struct ConsoleDesc {
    dgui::Rect rect{};
    ConsoleModel model{};
    WorkTrayFonts fonts{};
    WorkTrayStyle style{};
    SurfaceAvailability availability{};
    dgui::InputState input{};
    bool interactionEnabled = true;
    bool focused = false;
    dgui::Canvas* foregroundCanvas = nullptr;
};

struct ConsoleResult {
    std::vector<ConsoleIntent> intents;
};

[[nodiscard]] auto ValidateConsoleModel(const ConsoleModel& model) -> Result<void>;
[[nodiscard]] auto DrawConsole(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                               const ConsoleDesc& desc) -> Result<ConsoleResult>;

} // namespace duct::editor
