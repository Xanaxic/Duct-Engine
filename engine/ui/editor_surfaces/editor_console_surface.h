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

struct EditorConsoleContextModel {
    std::string_view stableId;
    std::string_view label;
};

struct EditorConsoleTranscriptEntryModel {
    std::string_view stableId;
    std::string_view context;
    std::string_view command;
    std::string_view response;
};

struct EditorConsoleModel {
    std::span<const EditorConsoleContextModel> contexts{};
    std::span<const EditorConsoleTranscriptEntryModel> transcript{};
    std::string_view activeContextId{};
    std::string_view search{};
    std::string_view draft{};
    float scroll = 0.0F;
    bool paused = false;
    bool wrap = true;
};

struct EditorSetConsoleContextIntent {
    std::string stableId;
};
struct EditorClearConsoleIntent {};
struct EditorSetConsolePausedIntent {
    bool paused = false;
};
struct EditorSetConsoleWrapIntent {
    bool wrap = true;
};
struct EditorSetConsoleSearchIntent {
    std::string search;
};
struct EditorSetConsoleDraftIntent {
    std::string draft;
};
struct EditorRequestConsoleHistoryIntent {
    int direction = 0;
};
struct EditorRequestConsoleCompletionIntent {};
struct EditorExecuteConsoleCommandIntent {};
struct EditorSetConsoleScrollIntent {
    float offset = 0.0F;
};

using EditorConsoleIntent =
    std::variant<EditorSetConsoleContextIntent, EditorClearConsoleIntent,
                 EditorSetConsolePausedIntent, EditorSetConsoleWrapIntent,
                 EditorSetConsoleSearchIntent, EditorSetConsoleDraftIntent,
                 EditorRequestConsoleHistoryIntent, EditorRequestConsoleCompletionIntent,
                 EditorExecuteConsoleCommandIntent, EditorSetConsoleScrollIntent>;

struct EditorConsoleDesc {
    dgui::DguiRect rect{};
    EditorConsoleModel model{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayStyle style{};
    EditorSurfaceAvailability availability{};
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
};

struct EditorConsoleResult {
    std::vector<EditorConsoleIntent> intents;
};

[[nodiscard]] auto ValidateEditorConsoleModel(const EditorConsoleModel& model) -> Result<void>;
[[nodiscard]] auto DrawEditorConsole(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                     const EditorConsoleDesc& desc) -> Result<EditorConsoleResult>;

} // namespace duct::editor
