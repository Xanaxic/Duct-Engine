#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <optional>
#include <string>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerConfirmation {
    None,
    RemoveProject,
    DeleteCustomTemplate,
    ResetRecentProjects,
};

// Project Manager product surface shared by the formal and dev-preview entries.
// Transient presentation state only. No index IO, native dialogs, or workspace handoff.
struct ProjectManagerSurfaceState {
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
    ui_runtime::UiUserScale settingsDisplayScale = ui_runtime::UiUserScale::Percent100;
    int settingsStartupBehavior = 0;
    int settingsUpdateChannel = 0;
    bool settingsCheckUpdatesAutomatically = true;
    int newProjectTemplateIndex = 0;
    bool newProjectInitialized = false;
    int saveTemplateSourceProjectIndex = 0;
    bool saveTemplateIncludeContent = true;
    bool saveTemplateIncludeConfig = true;
    bool saveTemplateIncludeDefaultScene = true;
    ProjectManagerConfirmation pendingConfirmation = ProjectManagerConfirmation::None;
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

struct ProjectManagerChromeDesc {
    float height = 0.0F;
    bool maximized = false;
};

struct ProjectManagerChromeResult {
    bool minimize = false;
    bool maximizeOrRestore = false;
    bool close = false;
};

struct ProjectManagerStartupErrorView {
    std::string_view summary;
    std::string_view detail;
};

[[nodiscard]] auto DrawProjectManagerChrome(dgui::DguiFrame& frame,
                                            const ProjectManagerSurfaceFonts& fonts,
                                            const ProjectManagerChromeDesc& desc)
    -> Result<ProjectManagerChromeResult>;

[[nodiscard]] auto DrawProjectManagerSurface(
    dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts,
    const ProjectManagerContentView& content, ProjectManagerSurfaceState& state,
    std::optional<ProjectManagerStartupErrorView> startupError, float contentTopInset = 0.0F,
    std::optional<ProjectManagerOperationFeedbackView> operationFeedback = std::nullopt)
    -> Result<ProjectManagerSurfaceResult>;

} // namespace duct::editor
