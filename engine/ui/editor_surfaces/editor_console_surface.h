#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_surfaces/editor_work_tray_style.h"

#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

struct ConsoleContextModel {
    std::string_view stableId;
    std::string_view label;
};

struct ConsoleTranscriptEntryModel {
    std::string_view stableId;
    std::string_view context;
    std::string_view command;
    std::string_view response;
};

struct ConsoleModel {
    std::span<const ConsoleContextModel> contexts{};
    std::span<const ConsoleTranscriptEntryModel> transcript{};
    std::string_view activeContextId{};
    std::string_view search{};
    std::string_view draft{};
    float scroll = 0.0F;
    bool paused = false;
    bool wrap = true;
};

struct SetConsoleContextIntent {
    std::string stableId;
};
struct ClearConsoleIntent {};
struct SetConsolePausedIntent {
    bool paused = false;
};
struct SetConsoleWrapIntent {
    bool wrap = true;
};
struct SetConsoleSearchIntent {
    std::string search;
};
struct SetConsoleDraftIntent {
    std::string draft;
};
struct RequestConsoleHistoryIntent {
    int direction = 0;
};
struct RequestConsoleCompletionIntent {};
struct ExecuteConsoleCommandIntent {};
struct SetConsoleScrollIntent {
    float offset = 0.0F;
};

using ConsoleIntent =
    std::variant<SetConsoleContextIntent, ClearConsoleIntent,
                 SetConsolePausedIntent, SetConsoleWrapIntent,
                 SetConsoleSearchIntent, SetConsoleDraftIntent,
                 RequestConsoleHistoryIntent, RequestConsoleCompletionIntent,
                 ExecuteConsoleCommandIntent, SetConsoleScrollIntent>;

struct ConsoleDesc {
    dgui::Rect rect{};
    ConsoleModel model{};
    WorkTrayFonts fonts{};
    WorkTrayStyle style{};
    SurfaceAvailability availability{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct ConsoleResult {
    std::vector<ConsoleIntent> intents;
};

[[nodiscard]] auto ValidateConsoleModel(const ConsoleModel& model) -> Result<void>;
[[nodiscard]] auto DrawConsole(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                     const ConsoleDesc& desc) -> Result<ConsoleResult>;

} // namespace duct::editor
