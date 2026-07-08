#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_badge.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <cstddef>
#include <span>

namespace duct::editor_widgets {

// A tall project entry: thumbnail placeholder + name/path/meta text + a tag
// group + an optional status badge + a favorite indicator. Purely presentation;
// the caller owns selection state, favorite state, and project IO.
//
// Reuses DuctBadgeKind for both tag pills and the status badge so no new visual
// vocabulary is introduced. The card is a single interactive unit (one row
// click); the favorite marker is a visual indicator in this version — toggling
// happens through the caller's own action surface, not by clicking the card.

struct DuctProjectCardTag {
    const char* label = nullptr;
    DuctBadgeKind kind = DuctBadgeKind::Tech;
};

struct DuctProjectCardDesc {
    const char* displayName = nullptr;
    const char* path = nullptr;
    // Optional trailing meta line (e.g. "Last opened 2 days ago"); empty hides it.
    const char* metaText = nullptr;
    std::span<const DuctProjectCardTag> tags{};
    // Optional status badge text (e.g. "Needs Upgrade"); empty hides the badge.
    const char* statusLabel = nullptr;
    DuctBadgeKind statusKind = DuctBadgeKind::Warning;
    bool hasThumbnail = false;
    imgui_theme::EditorIconRole thumbnailIconRole = imgui_theme::EditorIconRole::DuctLogo;
    bool favorite = false;
    bool selected = false;
    bool disabled = false;
    float width = 0.0F;
};

struct DuctProjectCardResult {
    bool clicked = false;
    bool hovered = false;
    bool active = false;
};

[[nodiscard]] auto DuctProjectCard(const ui_runtime::UiDrawContext& ui,
                                   const DuctProjectCardDesc& desc)
    -> Result<DuctProjectCardResult>;

} // namespace duct::editor_widgets
