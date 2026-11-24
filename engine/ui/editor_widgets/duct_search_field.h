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

enum class SearchFieldKind : std::uint8_t {
    Hierarchy,
    AssetBrowser,
    WorkTray,
    ProjectManager,
    ModalHeader,
};

struct SearchFieldDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    SearchFieldKind kind = SearchFieldKind::Hierarchy;
    std::string_view placeholder{};
    std::string* value = nullptr;
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    ui_theme::FontRole font = ui_theme::FontRole::Ui;
    ui_runtime::LayoutScale scale;
    float trailingWidth = 0.0F;
    bool focus = false;
};

struct SearchFieldResult {
    dgui::TextInputResult input{};
};

/// Draws one ordinary search field. Catalog Search is pending, so regional pixels stay as they
/// are: Hierarchy and Asset Browser keep inset + canvas hint; Work Tray keeps inset + TextInput
/// placeholder; Project Manager and modal headers have filled rounded chrome. Console input is not
/// this family.
[[nodiscard]] auto SearchField(const dgui::Context& context, dgui::Canvas& canvas,
                               const SearchFieldDesc& desc) -> Result<SearchFieldResult>;

} // namespace duct::editor_widgets
