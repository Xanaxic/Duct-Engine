#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor {

// Dev-only Project Manager visual skeleton.
// Fake data + target layout only. No index IO, no workspace handoff.
struct ProjectManagerVisualPreviewState {
    int activeTab = 0;     // 0 = Projects, 1 = Templates
    int selectedIndex = 0; // selected fake project card
    int sortPreset = 0;    // display-only
    char searchBuffer[128]{};
};

[[nodiscard]] auto DrawProjectManagerVisualPreview(const ui_runtime::UiDrawContext& ui,
                                                   ProjectManagerVisualPreviewState& state)
    -> Result<void>;

} // namespace duct::editor
