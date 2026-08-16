#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctSecondaryWindowChromeKind : std::uint8_t {
    Workspace,
    Tool,
};

enum class DuctSecondaryWindowChromeAction : std::uint8_t {
    None,
    ReturnAll,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct DuctSecondaryWindowChromeLayoutDesc {
    DuctSecondaryWindowChromeKind kind = DuctSecondaryWindowChromeKind::Workspace;
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = 32;
    std::int32_t buttonWidth = 46;
};

struct DuctSecondaryWindowChromeLayout {
    DuctSecondaryWindowChromeKind kind = DuctSecondaryWindowChromeKind::Workspace;
    DuctWindowChromeRect titleBarRect{};
    DuctWindowChromeRect titleRect{};
    DuctWindowChromeRect contextRect{};
    std::optional<DuctWindowChromeRect> returnAllButtonRect;
    std::optional<DuctWindowChromeRect> minimizeButtonRect;
    DuctWindowChromeRect maximizeButtonRect{};
    DuctWindowChromeRect closeButtonRect{};
};

struct DuctSecondaryWindowChromeVisualRoles {
    ui_theme::UiColorRole background = ui_theme::UiColorRole::SurfaceChrome;
    ui_theme::UiColorRole title = ui_theme::UiColorRole::TextPrimary;
    ui_theme::UiColorRole context = ui_theme::UiColorRole::TextSecondary;
    ui_theme::UiColorRole divider = ui_theme::UiColorRole::Divider;
};

struct DuctSecondaryWindowChromeDesc {
    dgui::DguiId id;
    dgui::DguiRect rect{};
    DuctSecondaryWindowChromeLayoutDesc layout;
    std::string_view title;
    std::string_view context;
    bool active = false;
    bool maximized = false;
};

struct DuctSecondaryWindowChromeResult {
    DuctSecondaryWindowChromeAction action = DuctSecondaryWindowChromeAction::None;
    DuctSecondaryWindowChromeLayout layout{};
};

[[nodiscard]] auto
BuildDuctSecondaryWindowChromeLayout(const DuctSecondaryWindowChromeLayoutDesc& desc)
    -> Result<DuctSecondaryWindowChromeLayout>;

[[nodiscard]] auto ResolveDuctSecondaryWindowChromeVisualRoles(bool active) noexcept
    -> DuctSecondaryWindowChromeVisualRoles;

[[nodiscard]] auto DuctSecondaryWindowChrome(const dgui::DguiContext& context,
                                             dgui::DguiCanvas& canvas,
                                             const DuctSecondaryWindowChromeDesc& desc)
    -> Result<DuctSecondaryWindowChromeResult>;

} // namespace duct::editor_widgets
