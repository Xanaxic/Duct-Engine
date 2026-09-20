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

using NativeStyleToken = std::uint8_t;

struct NativeDockStyleToken {
    NativeStyleToken style = 0;
    bool fontPushed = false;
    bool restoreNativeWindowBorderHoverPadding = false;
    float previousNativeWindowBorderHoverPadding = 0.0F;
};

enum class NativeDockPaneChromeMode : std::uint8_t {
    Docked,
    Floating,
};

[[nodiscard]] auto PushNativeStylePreset(const Context& context, const StyleScopeDesc& desc)
    -> Result<NativeStyleToken>;
[[nodiscard]] auto PushNativeModalPopupStyle(const Context& context) -> Result<NativeStyleToken>;
[[nodiscard]] auto
PushNativeDockHostStyle(const Context& context,
                        std::optional<ui_theme::FontBinding> fontOverride = std::nullopt,
                        const std::optional<DockSplitResizePolicy>& splitResize = std::nullopt)
    -> Result<NativeDockStyleToken>;
[[nodiscard]] auto
PushNativeDockPaneStyle(const Context& context,
                        std::optional<ui_theme::FontBinding> fontOverride = std::nullopt,
                        NativeDockPaneChromeMode chromeMode = NativeDockPaneChromeMode::Docked)
    -> Result<NativeDockStyleToken>;
[[nodiscard]] auto PushNativeAuxiliaryHostStyle() noexcept -> NativeStyleToken;
[[nodiscard]] auto PushNativePointerPreviewStyle() noexcept -> NativeStyleToken;
[[nodiscard]] auto PushNativeDragPreviewStyle(const Context& context) -> Result<NativeStyleToken>;
[[nodiscard]] auto PushNativeDragTargetStyle(const Context& context) -> Result<NativeStyleToken>;
[[nodiscard]] auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept
    -> NativeStyleToken;
[[nodiscard]] auto PushNativeDockLeadingAccessoryStyle(const Context& context,
                                                       float verticalPadding)
    -> Result<NativeStyleToken>;

void PopNativeStyle(NativeStyleToken token) noexcept;
void PopNativeDockStyle(NativeDockStyleToken token) noexcept;

} // namespace detail
} // namespace duct::dgui
