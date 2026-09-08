#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

struct SelectOptionDesc {
    dgui::Id id{};
    std::string_view label{};
};

struct SelectDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    std::span<const SelectOptionDesc> options{};
    dgui::Id selectedOption{};
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    bool disabled = false;
};

struct SelectResult {
    dgui::InteractionResult trigger{};
    std::optional<dgui::Id> committedOption{};
    bool popupVisible = false;
};

/// Draws the catalog-approved ordinary dropdown selection control.
///
/// The widget borrows option identities and labels for the current frame. It owns only popup
/// interaction; the caller retains the selected value and copies a committed identity into its
/// typed intent before the borrowed option storage expires.
[[nodiscard]] auto Select(const dgui::Context& context, dgui::Canvas& canvas,
                              const SelectDesc& desc) -> Result<SelectResult>;

} // namespace duct::editor_widgets
