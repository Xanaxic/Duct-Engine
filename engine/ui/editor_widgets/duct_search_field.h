#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctSearchFieldKind : std::uint8_t {
    Hierarchy,
    AssetBrowser,
    WorkTray,
    ProjectManager,
};

struct DuctSearchFieldDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctSearchFieldKind kind = DuctSearchFieldKind::Hierarchy;
    std::string_view placeholder{};
    std::string* value = nullptr;
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    ui_theme::UiFontRole font = ui_theme::UiFontRole::Ui;
    ui_runtime::UiLayoutScale scale;
};

struct DuctSearchFieldResult {
    dgui::DguiTextInputResult input{};
};

/// Draws one ordinary search field. Catalog Search is pending, so regional pixels stay as they
/// are: Hierarchy and Asset Browser keep inset + canvas hint; Work Tray keeps inset + TextInput
/// placeholder; Project Manager keeps filled rounded chrome. Console command input is not this
/// family.
[[nodiscard]] auto DuctSearchField(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                   const DuctSearchFieldDesc& desc)
    -> Result<DuctSearchFieldResult>;

} // namespace duct::editor_widgets
