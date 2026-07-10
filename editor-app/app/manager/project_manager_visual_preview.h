#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor {

// Dev-only Project Manager visual skeleton.
// Fake data + target layout only. No index IO, no workspace handoff.
struct ProjectManagerVisualPreviewState {
    int activeTab = 0;     // 0 = Projects, 1 = Templates
    int selectedIndex = 0; // selected fake project card
    bool detailDrawerOpen = false;
    int sortPreset = 0; // display-only
    char searchBuffer[128]{};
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
