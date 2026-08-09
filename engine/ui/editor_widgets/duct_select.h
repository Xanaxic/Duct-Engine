#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

struct DuctSelectOptionDesc {
    dgui::DguiId id{};
    std::string_view label{};
};

struct DuctSelectDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::span<const DuctSelectOptionDesc> options{};
    dgui::DguiId selectedOption{};
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    bool disabled = false;
};

struct DuctSelectResult {
    dgui::DguiInteractionResult trigger{};
    std::optional<dgui::DguiId> committedOption{};
    bool popupVisible = false;
};

/// Draws the catalog-approved ordinary dropdown selection control.
///
/// The widget borrows option identities and labels for the current frame. It owns only popup
/// interaction; the caller retains the selected value and copies a committed identity into its
/// typed intent before the borrowed option storage expires.
[[nodiscard]] auto DuctSelect(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                              const DuctSelectDesc& desc) -> Result<DuctSelectResult>;

} // namespace duct::editor_widgets
