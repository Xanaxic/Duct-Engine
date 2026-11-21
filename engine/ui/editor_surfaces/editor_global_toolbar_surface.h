#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace duct::dgui {
class Frame;
}

namespace duct::editor {

enum class GlobalCommand : std::uint8_t {
    NewDocument,
    OpenDocument,
    SaveDocument,
    Undo,
    Redo,
    Play,
    Simulate,
    Stop,
};
namespace global_toolbar {
enum class PlayMode : std::uint8_t { Play, Simulate };
}

struct GlobalToolbarModel {
    WorkspacePage activePage = WorkspacePage::Scene;
    ui_runtime::UserScale uiScale = ui_runtime::UserScale::Percent100;
    std::optional<global_toolbar::PlayMode> runningMode;
    bool startSessionAvailable = false;
    bool stopSessionAvailable = false;
    bool sceneEditAvailable = true;
    // Defaults preserve existing consumers. Product hosts must project live command availability.
    bool saveDocumentAvailable = true;
    bool undoAvailable = true;
    bool redoAvailable = true;
};

struct GlobalToolbarFonts {
    ui_theme::FontBinding label{};
    ui_theme::FontBinding body{};
};

struct GlobalToolbarShortcuts {
    std::string_view save, undo, redo, play, simulate;
};

struct GlobalToolbarStyle {
    dgui::Color background = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color inset = 0;
    dgui::Color border = 0;
    dgui::Color text = 0;
    dgui::Color secondary = 0;
    dgui::Color accent = 0;
    dgui::Color surfaceSelected = 0;
};

struct GlobalToolbarShellAnchors {
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
};

struct GlobalToolbarDesc {
    dgui::Rect rect{};
    GlobalToolbarShellAnchors shellAnchors{};
    GlobalToolbarModel model{};
    GlobalToolbarFonts fonts{};
    GlobalToolbarShortcuts shortcuts{};
    GlobalToolbarStyle style{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct GlobalCommandIntent {
    GlobalCommand command = GlobalCommand::NewDocument;
};

struct SelectWorkspacePageIntent {
    WorkspacePage page = WorkspacePage::Scene;
};

struct SelectUiScaleIntent {
    ui_runtime::UserScale scale = ui_runtime::UserScale::Percent100;
};
using GlobalToolbarIntent =
    std::variant<GlobalCommandIntent, SelectWorkspacePageIntent, SelectUiScaleIntent>;

struct GlobalToolbarResult {
    std::vector<GlobalToolbarIntent> intents;
};

[[nodiscard]] auto DrawGlobalToolbar(dgui::Frame& frame, dgui::Canvas& canvas,
                                     const GlobalToolbarDesc& desc) -> Result<GlobalToolbarResult>;

} // namespace duct::editor
