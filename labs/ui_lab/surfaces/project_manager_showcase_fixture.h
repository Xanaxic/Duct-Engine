#pragma once

// UI Lab showcase surface: a pixel-target reconstruction of the Project Manager
// mockup (tab bar + toolbar + project card list + detail panel + status bar).
//
// This is a sandbox-only visual assembly built from certified editor widgets
// (DuctTabBar, DuctProjectCard, DuctTextButton) plus themed raw ImGui for the
// search box, sort combo, and status bar. It uses hard-coded fake data and does
// NOT touch the real Project Manager surface or any persistence — it exists so
// the layout can be iterated against the target image before anything graduates
// back into the product surface.

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_widgets/duct_tab_bar.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <array>
#include <cstdint>

namespace duct::ui_lab {

struct UiLabAppState;

// Local interaction state for the showcase. Purely presentational selections;
// no project identity, no IO.
struct ProjectManagerShowcaseState {
    editor_widgets::DuctTabBarState tabs{
        .activeItemId = editor_widgets::DuctTabBarItemId{.value = 1U}};
    std::int32_t selectedRow = 0;
    int sortIndex = 0;
    std::array<char, 96> search{};
};

[[nodiscard]] auto DrawUiLabProjectManagerShowcasePage(UiLabAppState& state,
                                                       const ui_runtime::UiDrawContext& ui,
                                                       const dgui::DguiContext* dgui)
    -> Result<void>;

} // namespace duct::ui_lab
