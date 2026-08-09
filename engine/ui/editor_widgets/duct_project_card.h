#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_badge.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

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

// Optional geometry overrides for DuctProjectCard. All fields default to the
// widget's built-in hardcoded values, so a nullptr DuctProjectCardDesc::style
// (the default) preserves the component's deterministic compact geometry.
// Optional style overrides for live tuning / experiments. Production callers
// should leave style unset and rely on the defaults below.
struct DuctProjectCardStyle {
    // Thumbnail square size relative to the card content height. thumbSize =
    // thumbnailInset * (cardHeight - pad * 2). 1.0 reproduces the current
    // "fill the available square" behavior.
    float thumbnailInset = 1.0F;
    // Inter-row gap as a fraction of the DGUI small gap metric. Current
    // hardcoded value is gap * 0.6F.
    float rowGapRatio = 0.6F;
    // Minimum card height as a multiple of the DGUI row-height metric.
    // Current hardcoded value is rowHeight * 2.6F.
    float minHeightRows = 2.6F;
    // Selected-state accent bar width as a multiple of the DGUI border metric,
    // floored at 2px. Current hardcoded value is max(2, border * 2.0F).
    float accentWidthScale = 2.0F;
    // Favorite star inner-vertex radius as a fraction of the outer radius.
    // Current hardcoded value is radius * 0.5F.
    float starInnerRatio = 0.5F;
};

struct DuctProjectCardDesc {
    dgui::DguiId id{};
    const char* displayName = nullptr;
    const char* path = nullptr;
    // Optional trailing meta line (e.g. "Last opened 2 days ago"); empty hides it.
    const char* metaText = nullptr;
    std::span<const DuctProjectCardTag> tags{};
    // Optional status badge text (e.g. "Needs Upgrade"); empty hides the badge.
    const char* statusLabel = nullptr;
    DuctBadgeKind statusKind = DuctBadgeKind::Warning;
    bool hasThumbnail = false;
    ui_theme::EditorIconRole thumbnailIconRole = ui_theme::EditorIconRole::DuctLogo;
    bool favorite = false;
    bool selected = false;
    bool disabled = false;
    float width = 0.0F;
    // Optional geometry override; nullptr uses DuctProjectCardStyle{} defaults,
    // which are pixel-identical to the widget's prior hardcoded behavior.
    const DuctProjectCardStyle* style = nullptr;
};

struct DuctProjectCardResult {
    bool clicked = false;
    bool hovered = false;
    bool active = false;
};

[[nodiscard]] auto DuctProjectCard(const dgui::DguiContext& context,
                                   const DuctProjectCardDesc& desc)
    -> Result<DuctProjectCardResult>;

} // namespace duct::editor_widgets
