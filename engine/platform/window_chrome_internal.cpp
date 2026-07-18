#include "engine/platform/window_chrome_internal.h"

namespace duct::platform::detail {

namespace {

[[nodiscard]] auto RectContains(const WindowChromeRect& rect, std::int32_t x,
                                std::int32_t y) noexcept -> bool {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

} // namespace

auto IsResizeHitTestRegion(WindowHitTestRegion region) noexcept -> bool {
    switch (region) {
    case WindowHitTestRegion::ResizeLeft:
    case WindowHitTestRegion::ResizeRight:
    case WindowHitTestRegion::ResizeTop:
    case WindowHitTestRegion::ResizeBottom:
    case WindowHitTestRegion::ResizeTopLeft:
    case WindowHitTestRegion::ResizeTopRight:
    case WindowHitTestRegion::ResizeBottomLeft:
    case WindowHitTestRegion::ResizeBottomRight:
        return true;
    case WindowHitTestRegion::Client:
    case WindowHitTestRegion::Caption:
    case WindowHitTestRegion::MinimizeButton:
    case WindowHitTestRegion::MaximizeButton:
    case WindowHitTestRegion::CloseButton:
        return false;
    }
    return false;
}

auto ResolveWindowHitTestRegion(const std::optional<WindowHitTestProvider>& provider,
                                std::int32_t providerWidth, std::int32_t providerHeight,
                                std::int32_t xProvider, std::int32_t yProvider) noexcept
    -> WindowHitTestRegion {
    if (providerWidth <= 0 || providerHeight <= 0 || xProvider < 0 || yProvider < 0 ||
        xProvider >= providerWidth || yProvider >= providerHeight) {
        return WindowHitTestRegion::Client;
    }

    if (provider.has_value()) {
        for (const auto& region : provider->regions) {
            if (RectContains(region.rect, xProvider, yProvider)) {
                return region.region;
            }
        }
    }

    const std::int32_t resizeBorder = provider.has_value() ? provider->fallbackResizeBorder : 6;
    const std::int32_t titleBarHeight =
        provider.has_value() ? provider->fallbackTitleBarHeight : 32;
    if (resizeBorder < 0 || titleBarHeight < 0) {
        return WindowHitTestRegion::Client;
    }

    const bool left = xProvider < resizeBorder;
    const bool right = xProvider >= providerWidth - resizeBorder;
    const bool top = yProvider < resizeBorder;
    const bool bottom = yProvider >= providerHeight - resizeBorder;
    if (top && left) {
        return WindowHitTestRegion::ResizeTopLeft;
    }
    if (top && right) {
        return WindowHitTestRegion::ResizeTopRight;
    }
    if (bottom && left) {
        return WindowHitTestRegion::ResizeBottomLeft;
    }
    if (bottom && right) {
        return WindowHitTestRegion::ResizeBottomRight;
    }
    if (left) {
        return WindowHitTestRegion::ResizeLeft;
    }
    if (right) {
        return WindowHitTestRegion::ResizeRight;
    }
    if (top) {
        return WindowHitTestRegion::ResizeTop;
    }
    if (bottom) {
        return WindowHitTestRegion::ResizeBottom;
    }
    if (yProvider < titleBarHeight) {
        return WindowHitTestRegion::Caption;
    }
    return WindowHitTestRegion::Client;
}

} // namespace duct::platform::detail
