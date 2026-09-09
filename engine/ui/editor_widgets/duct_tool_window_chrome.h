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

enum class ToolWindowChromeAction : std::uint8_t {
    None,
    ToggleMaximize,
    Close,
};

inline constexpr std::int32_t kToolWindowChromeHeight = 28;
inline constexpr std::int32_t kToolWindowControlWidth = 36;

struct ToolWindowChromeLayoutDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = kToolWindowChromeHeight;
    std::int32_t buttonWidth = kToolWindowControlWidth;
};

struct ToolWindowChromeLayout {
    WindowChromeRect titleBarRect{};
    std::optional<WindowChromeRect> titleRect;
    std::optional<WindowChromeRect> maximizeButtonRect;
    std::optional<WindowChromeRect> closeButtonRect;
};

struct ToolWindowChromeVisualRoles {
    ui_theme::ColorRole background = ui_theme::ColorRole::SurfaceChrome;
    ui_theme::ColorRole title = ui_theme::ColorRole::TextPrimary;
    ui_theme::ColorRole divider = ui_theme::ColorRole::Divider;
};

struct ToolWindowChromeDesc {
    dgui::Id id;
    dgui::Rect rect{};
    ToolWindowChromeLayoutDesc layout;
    std::string_view title;
    bool active = false;
    bool maximized = false;
};

struct ToolWindowChromeResult {
    ToolWindowChromeAction action = ToolWindowChromeAction::None;
    ToolWindowChromeLayout layout{};
};

[[nodiscard]] auto BuildToolWindowChromeLayout(const ToolWindowChromeLayoutDesc& desc)
    -> Result<ToolWindowChromeLayout>;

[[nodiscard]] auto ResolveToolWindowChromeVisualRoles(bool active) noexcept
    -> ToolWindowChromeVisualRoles;

[[nodiscard]] auto ToolWindowChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                        const ToolWindowChromeDesc& desc)
    -> Result<ToolWindowChromeResult>;

} // namespace duct::editor_widgets
