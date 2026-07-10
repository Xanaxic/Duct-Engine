#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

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

struct ProjectManagerVisualPreviewFonts {
    imgui_theme::EditorFontBinding heading{};
    imgui_theme::EditorFontBinding ui{};
    imgui_theme::EditorFontBinding small{};
};

[[nodiscard]] auto
ResolveProjectManagerVisualPreviewFonts(imgui_theme::IEditorFontResolver& resolver, float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts>;

[[nodiscard]] auto DrawProjectManagerVisualPreview(const ui_runtime::UiDrawContext& ui,
                                                   const ProjectManagerVisualPreviewFonts& fonts,
                                                   ProjectManagerVisualPreviewState& state)
    -> Result<void>;

} // namespace duct::editor
