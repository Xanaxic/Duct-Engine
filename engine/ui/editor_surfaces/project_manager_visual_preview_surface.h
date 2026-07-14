#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_intent.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_model.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"

#include <optional>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerVisualConfirmation {
    None,
    RemoveProject,
    DeleteCustomTemplate,
};

// Dev-only Project Manager visual skeleton.
// Fake data + target layout only. No index IO, no workspace handoff.
struct ProjectManagerVisualPreviewState {
    int activeTab = 0;     // 0 = Projects, 1 = Templates
    int selectedIndex = 0; // selected fake project card
    int selectedTemplateIndex = 0;
    int templateFilter = 0; // 0 = All, 1 = Built-in, 2 = Custom
    bool detailDrawerOpen = false;
    bool settingsOpen = false;
    bool newProjectOpen = false;
    bool saveTemplateOpen = false;
    bool confirmationOpen = false;
    bool startupErrorOpen = false;
    int sortPreset = 0; // display-only
    int settingsLanguage = 0;
    int settingsDisplayScale = 0;
    int settingsStartupBehavior = 0;
    int settingsUpdateChannel = 0;
    bool settingsCheckUpdatesAutomatically = true;
    int newProjectTemplateIndex = 0;
    bool newProjectInitialized = false;
    int saveTemplateSourceProjectIndex = 0;
    bool saveTemplateIncludeContent = true;
    bool saveTemplateIncludeConfig = true;
    bool saveTemplateIncludeDefaultScene = true;
    ProjectManagerVisualConfirmation pendingConfirmation = ProjectManagerVisualConfirmation::None;
    int pendingConfirmationIndex = 0;
    char searchBuffer[128]{};
    char templateSearchBuffer[128]{};
    char settingsProjectLocation[260] = R"(D:\Projects)";
    char newProjectName[128] = "My Project";
    char newProjectLocation[260] = R"(D:\Projects)";
    char saveTemplateName[128]{};
    char saveTemplateDescription[256]{};
};

struct ProjectManagerVisualChromeDesc {
    float height = 0.0F;
    bool maximized = false;
};

struct ProjectManagerVisualChromeResult {
    bool minimize = false;
    bool maximizeOrRestore = false;
    bool close = false;
};

struct ProjectManagerVisualStartupErrorView {
    std::string_view summary;
    std::string_view detail;
};

[[nodiscard]] auto DrawProjectManagerVisualChrome(dgui::DguiFrame& frame,
                                                  const ProjectManagerVisualPreviewFonts& fonts,
                                                  const ProjectManagerVisualChromeDesc& desc)
    -> Result<ProjectManagerVisualChromeResult>;

[[nodiscard]] auto DrawProjectManagerVisualPreview(dgui::DguiFrame& frame,
                                                   const ProjectManagerVisualPreviewFonts& fonts,
                                                   const ProjectManagerVisualContentView& content,
                                                   ProjectManagerVisualPreviewState& state,
                                                   std::optional<ProjectManagerVisualStartupErrorView>
                                                       startupError,
                                                   float contentTopInset = 0.0F)
    -> Result<ProjectManagerVisualSurfaceResult>;

} // namespace duct::editor
