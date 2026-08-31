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

enum class DuctToolWindowChromeAction : std::uint8_t {
    None,
    MaximizeOrRestore,
    Close,
};

inline constexpr std::int32_t kDuctToolWindowChromeHeight = 28;
inline constexpr std::int32_t kDuctToolWindowControlWidth = 36;

struct DuctToolWindowChromeLayoutDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = kDuctToolWindowChromeHeight;
    std::int32_t buttonWidth = kDuctToolWindowControlWidth;
};

struct DuctToolWindowChromeLayout {
    DuctWindowChromeRect titleBarRect{};
    std::optional<DuctWindowChromeRect> titleRect;
    std::optional<DuctWindowChromeRect> maximizeButtonRect;
    std::optional<DuctWindowChromeRect> closeButtonRect;
};

struct DuctToolWindowChromeVisualRoles {
    ui_theme::UiColorRole background = ui_theme::UiColorRole::SurfaceChrome;
    ui_theme::UiColorRole title = ui_theme::UiColorRole::TextPrimary;
    ui_theme::UiColorRole divider = ui_theme::UiColorRole::Divider;
};

struct DuctToolWindowChromeDesc {
    dgui::DguiId id;
    dgui::DguiRect rect{};
    DuctToolWindowChromeLayoutDesc layout;
    std::string_view title;
    bool active = false;
    bool maximized = false;
};

struct DuctToolWindowChromeResult {
    DuctToolWindowChromeAction action = DuctToolWindowChromeAction::None;
    DuctToolWindowChromeLayout layout{};
};

[[nodiscard]] auto BuildDuctToolWindowChromeLayout(const DuctToolWindowChromeLayoutDesc& desc)
    -> Result<DuctToolWindowChromeLayout>;

[[nodiscard]] auto ResolveDuctToolWindowChromeVisualRoles(bool active) noexcept
    -> DuctToolWindowChromeVisualRoles;

[[nodiscard]] auto DuctToolWindowChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                        const DuctToolWindowChromeDesc& desc)
    -> Result<DuctToolWindowChromeResult>;

} // namespace duct::editor_widgets
