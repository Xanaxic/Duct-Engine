#pragma once

// Live widget-inspector state for the UI Lab.
//
// Holds a MUTABLE draft copy of the theme source tokens plus the DuctProjectCard
// geometry overrides. The inspector window mutates this draft; the render path
// reapplies it to the theme runtime each frame (when livePreview is on) so the
// Project Manager Showcase updates without a recompile. The draft auto-persists
// to a gitignored TOML scratch file and can be exported back to C++ source.
//
// This is lab-only scaffolding: it depends downward on engine (theme tokens +
// the graduated DuctProjectCardStyle) and is never consumed by product code.

#include "engine/ui/editor_widgets/duct_project_card.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <array>

namespace duct::ui_lab {

// Mutable design-time state. Colors/spacing/rounding/border live in draftSource;
// card geometry lives in cardStyle. Fonts are intentionally NOT editable here —
// the atlas bakes fixed sizes, so re-resolving a mutated font spec would fail.
struct UiLabWidgetInspectorState {
    imgui_theme::EditorThemeSourceTokens draftSource{};
    editor_widgets::DuctProjectCardStyle cardStyle{};

    // Master switch: when true the render path reapplies draftSource each frame;
    // when false it reapplies the compiled theme defaults so the draft is bypassed
    // cleanly without discarding it.
    bool livePreview = true;

    // True once the draft has been seeded from the compiled source. Guards the
    // one-time load-from-disk in the render path.
    bool initialized = false;

    // Export-to-source scratch buffer, filled on demand by the inspector window.
    // Large enough for the full color+spacing block plus the card-style block.
    std::array<char, 4096> exportBuffer{};
    bool exportValid = false;
};

} // namespace duct::ui_lab
