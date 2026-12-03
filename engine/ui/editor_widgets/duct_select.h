#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

struct SelectOptionDesc {
    dgui::Id id{};
    std::string_view label{};
    std::optional<ui_theme::EditorIconRole> iconRole{};
    bool iconOnly = false;
    bool disabled = false;
    // Non-interactive section heading immediately before this option.
    std::string_view sectionLabel{};
    std::optional<dgui::Color> swatchColor{};
};

enum class SelectTriggerStyle { Standard, CompactInset, LayerChip };

struct SelectDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    std::span<const SelectOptionDesc> options{};
    dgui::Id selectedOption{};
    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui;
    bool disabled = false;
    bool inset = false;
    SelectTriggerStyle triggerStyle = SelectTriggerStyle::Standard;
    std::string_view placeholder{};
    float popupMinWidth = 0.0F;
    std::optional<dgui::Rect> popupBounds{};
};

struct SelectResult {
    dgui::InteractionResult trigger{};
    std::optional<dgui::Id> committedOption{};
    bool popupVisible = false;
};

struct SelectTriggerDesc {
    dgui::Rect rect{};
    std::string_view label{};
    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui;
    dgui::InteractionResult interaction{};
    bool open = false;
    bool disabled = false;
    bool inset = false;
    SelectTriggerStyle triggerStyle = SelectTriggerStyle::Standard;
    std::optional<dgui::Color> swatchColor{};
};

enum class SelectPopupRegion {
    Ordinary,
    Inset,
    ViewportText,
    ViewportLayout,
};

struct SelectPopupDesc {
    dgui::Id id{};
    dgui::Rect anchor{};
    std::span<const SelectOptionDesc> options{};
    dgui::Id selectedOption{};
    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui;
    SelectPopupRegion region = SelectPopupRegion::Ordinary;
    bool openRequested = false;
    bool closeRequested = false;
    bool interactionEnabled = true;
    float minWidth = 0.0F;
    std::optional<dgui::Rect> bounds{};
};

struct SelectPopupResult {
    std::optional<dgui::Id> committedOption{};
    bool visible = false;
};

/// Draws the shared candidate popup below its anchor. Option identities and labels are borrowed
/// for the frame; the caller owns the selected value and consumes a committed identity once.
[[nodiscard]] auto SelectPopup(const dgui::Context& context, dgui::Canvas& canvas,
                               const SelectPopupDesc& desc) -> Result<SelectPopupResult>;

/// Draws ordinary Select trigger chrome from the supplied state, without hit-testing or popup.
[[nodiscard]] auto DrawSelectTrigger(const dgui::Context& context, dgui::Canvas& canvas,
                                     const SelectTriggerDesc& desc) -> Result<void>;

/// Draws the catalog-approved ordinary dropdown selection control.
///
/// The widget borrows option identities and labels for the current frame. It owns only popup
/// interaction; the caller retains the selected value and copies a committed identity into its
/// typed intent before the borrowed option storage expires.
[[nodiscard]] auto Select(const dgui::Context& context, dgui::Canvas& canvas,
                          const SelectDesc& desc) -> Result<SelectResult>;

} // namespace duct::editor_widgets
