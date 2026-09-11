#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <optional>
#include <string>
#include <string_view>

namespace duct::editor::project_manager {

enum class Confirmation {
    None,
    RemoveProject,
    DeleteCustomTemplate,
    ResetRecentProjects,
};

// Project Manager product surface shared by the formal and dev-preview entries.
// Transient presentation state only. No index IO, native dialogs, or workspace handoff.
struct SurfaceState {
    int activeTab = 0;     // 0 = Projects, 1 = Templates
    int selectedIndex = 0; // source collection index; -1 means no visible project
    int selectedTemplateIndex = 0;
    int templateFilter = 0; // 0 = All, 1 = Built-in, 2 = Custom
    bool detailDrawerOpen = false;
    bool settingsOpen = false;
    bool newProjectOpen = false;
    bool saveTemplateOpen = false;
    bool confirmationOpen = false;
    bool startupErrorOpen = false;
    bool operationFeedbackOpen = false;
    bool operationFeedbackDetailScrollResetPending = false;
    int sortPreset = 0;
    int settingsLanguage = 0;
    ui_runtime::UserScale settingsDisplayScale = ui_runtime::UserScale::Percent100;
    int settingsStartupBehavior = 0;
    int settingsUpdateChannel = 0;
    bool settingsCheckUpdatesAutomatically = true;
    int newProjectTemplateIndex = 0;
    bool newProjectInitialized = false;
    int saveTemplateSourceProjectIndex = 0;
    bool saveTemplateIncludeContent = true;
    bool saveTemplateIncludeConfig = true;
    bool saveTemplateIncludeDefaultScene = true;
    Confirmation pendingConfirmation = Confirmation::None;
    int pendingConfirmationIndex = 0;
    char searchBuffer[128]{};
    char templateSearchBuffer[128]{};
    // Preview fixture defaults. Formal route construction clears both location values.
    std::string settingsProjectLocation = R"(D:\Projects)";
    char newProjectName[128] = "My Project";
    std::string newProjectLocation = R"(D:\Projects)";
    char saveTemplateName[128]{};
    char saveTemplateDescription[256]{};
};

struct ChromeDesc {
    float height = 0.0F;
    bool maximized = false;
};

struct ChromeResult {
    bool minimize = false;
    bool maximizeOrRestore = false;
    bool close = false;
};

struct StartupErrorView {
    std::string_view summary;
    std::string_view detail;
};

[[nodiscard]] auto DrawChrome(dgui::Frame& frame, const SurfaceFonts& fonts, const ChromeDesc& desc)
    -> Result<ChromeResult>;

[[nodiscard]] auto DrawSurface(
    dgui::Frame& frame, const SurfaceFonts& fonts, const ContentView& content, SurfaceState& state,
    std::optional<StartupErrorView> startupError, float contentTopInset = 0.0F,
    std::optional<OperationFeedbackView> operationFeedback = std::nullopt) -> Result<SurfaceResult>;

} // namespace duct::editor::project_manager
