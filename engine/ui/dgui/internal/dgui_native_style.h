#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>

namespace duct::dgui {

class Context;
struct StyleScopeDesc;

namespace detail {

using DguiNativeStyleToken = std::uint8_t;

struct DguiNativeDockStyleToken {
    DguiNativeStyleToken style = 0;
    bool fontPushed = false;
    bool restoreNativeWindowBorderHoverPadding = false;
    float previousNativeWindowBorderHoverPadding = 0.0F;
};

enum class DguiNativeDockPaneChromeMode : std::uint8_t {
    Docked,
    Floating,
};

[[nodiscard]] auto PushNativeStylePreset(const Context& context, const StyleScopeDesc& desc)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto PushNativeModalPopupStyle(const Context& context)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto
PushNativeDockHostStyle(const Context& context,
                        std::optional<ui_theme::UiFontBinding> fontOverride = std::nullopt,
                        const std::optional<DockSplitResizePolicy>& splitResize = std::nullopt)
    -> Result<DguiNativeDockStyleToken>;
[[nodiscard]] auto PushNativeDockPaneStyle(
    const Context& context, std::optional<ui_theme::UiFontBinding> fontOverride = std::nullopt,
    DguiNativeDockPaneChromeMode chromeMode = DguiNativeDockPaneChromeMode::Docked)
    -> Result<DguiNativeDockStyleToken>;
[[nodiscard]] auto PushNativeAuxiliaryHostStyle() noexcept -> DguiNativeStyleToken;
[[nodiscard]] auto PushNativePointerPreviewStyle() noexcept -> DguiNativeStyleToken;
[[nodiscard]] auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept
    -> DguiNativeStyleToken;
[[nodiscard]] auto PushNativeDockLeadingAccessoryStyle(const Context& context,
                                                       float verticalPadding)
    -> Result<DguiNativeStyleToken>;

void PopNativeStyle(DguiNativeStyleToken token) noexcept;
void PopNativeDockStyle(DguiNativeDockStyleToken token) noexcept;

} // namespace detail
} // namespace duct::dgui
