#include "editor_chrome_controller.h"

#include "engine/platform/window.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

void AddHitTestRect(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    provider.regions.push_back(platform::WindowHitTestRect{
        .region = region,
        .rect =
            platform::WindowChromeRect{
                .x = x,
                .y = y,
                .width = width,
                .height = height,
            },
    });
}

[[nodiscard]] auto ToChromeRect(const editor_widgets::DuctWindowChromeRect& rect)
    -> platform::WindowChromeRect {
    return platform::WindowChromeRect{
        .x = static_cast<std::int32_t>(rect.x),
        .y = static_cast<std::int32_t>(rect.y),
        .width = static_cast<std::int32_t>(rect.width),
        .height = static_cast<std::int32_t>(rect.height),
    };
}

[[nodiscard]] auto WithoutTopResizeBorder(const editor_widgets::DuctWindowChromeRect& rect,
                                          std::int32_t resizeBorder) -> platform::WindowChromeRect {
    auto chromeRect = ToChromeRect(rect);
    chromeRect.y += resizeBorder;
    chromeRect.height -= resizeBorder;
    return chromeRect;
}

void AddHitTestRect(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                    platform::WindowChromeRect rect) {
    AddHitTestRect(provider, region, rect.x, rect.y, rect.width, rect.height);
}

} // namespace

auto EditorChromeController::ValidateLayoutTokens(const EditorChromeLayoutTokens& tokens)
    -> Result<void> {
    if (tokens.titleBarHeight <= 0 || tokens.buttonWidth <= 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController layout tokens require positive title/button metrics");
    }
    if (tokens.resizeBorder < 0 || tokens.resizeBorder >= tokens.titleBarHeight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController layout tokens require resize border within title bar");
    }
    if (tokens.dragWidth < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController layout tokens require non-negative drag");
    }
    return Result<void>::Ok();
}

auto EditorChromeController::SetLayoutTokens(const EditorChromeLayoutTokens& tokens)
    -> Result<void> {
    auto validation = ValidateLayoutTokens(tokens);
    if (validation.IsErr()) {
        return validation;
    }
    layoutTokens_ = tokens;
    return Result<void>::Ok();
}

auto EditorChromeController::LayoutTokens() const noexcept -> const EditorChromeLayoutTokens& {
    return layoutTokens_;
}

auto EditorChromeController::Initialize(platform::Window& window,
                                        const editor_framework::EditorWindowSettings& settings)
    -> Result<void> {
    auto tokenValidation = ValidateLayoutTokens(layoutTokens_);
    if (tokenValidation.IsErr()) {
        return tokenValidation;
    }
    auto mode = window.SetChromeMode(settings.chromeMode);
    if (mode.IsErr()) {
        return Result<void>::Err(mode.GetError(), "EditorChromeController chrome mode: " +
                                                      std::string(mode.GetMessage()));
    }

    if (settings.placement.has_value()) {
        auto placement = window.SetPlacement(*settings.placement);
        if (placement.IsErr()) {
            return Result<void>::Err(placement.GetError(),
                                     "EditorChromeController placement restore: " +
                                         std::string(placement.GetMessage()));
        }
    }

    chromeMode_ = settings.chromeMode;
    initialized_ = true;
    return Result<void>::Ok();
}

auto EditorChromeController::SubmitCustomChromeFrame(platform::Window& window) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController is not initialized");
    }
    if (chromeMode_ != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }

    auto logicalSize = window.GetLogicalSize();
    if (logicalSize.IsErr()) {
        return Result<void>::Err(logicalSize.GetError(), "EditorChromeController logical size: " +
                                                             std::string(logicalSize.GetMessage()));
    }

    const auto [width, height] = logicalSize.Unwrap();
    if (width == 0 || height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController requires a non-zero window size");
    }

    auto stripResult =
        editor_widgets::DuctWindowChromeButtonStrip(editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = width,
            .titleBarHeight = layoutTokens_.titleBarHeight,
            .buttonWidth = layoutTokens_.buttonWidth,
        });
    if (stripResult.IsErr()) {
        return Result<void>::Err(stripResult.GetError(), "EditorChromeController button strip: " +
                                                             std::string(stripResult.GetMessage()));
    }
    return SubmitHitTestProvider(window, BuildHitTestProvider(width, stripResult.Unwrap()));
}

auto EditorChromeController::BuildHitTestProvider(
    std::uint32_t logicalWidth,
    const editor_widgets::DuctWindowChromeButtonStripResult& strip) const
    -> platform::WindowHitTestProvider {
    const EditorChromeLayoutTokens& tokens = layoutTokens_;
    const auto width = static_cast<std::int32_t>(logicalWidth);
    const auto titleBar = ToChromeRect(strip.titleBarRect);
    const auto buttonStrip = ToChromeRect(strip.buttonStripRect);
    const std::int32_t captionWidth = std::min(tokens.dragWidth, std::max(0, buttonStrip.x));

    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = titleBar.height;
    provider.fallbackResizeBorder = tokens.resizeBorder;
    provider.regions.reserve(10);

    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopLeft, 0, 0,
                   tokens.resizeBorder, tokens.resizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopRight,
                   width - tokens.resizeBorder, 0, tokens.resizeBorder, tokens.resizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTop, tokens.resizeBorder, 0,
                   width - (tokens.resizeBorder * 2), tokens.resizeBorder);

    AddHitTestRect(provider, platform::WindowHitTestRegion::MinimizeButton,
                   WithoutTopResizeBorder(strip.minimizeButtonRect, tokens.resizeBorder));
    AddHitTestRect(provider, platform::WindowHitTestRegion::MaximizeButton,
                   WithoutTopResizeBorder(strip.maximizeButtonRect, tokens.resizeBorder));
    AddHitTestRect(provider, platform::WindowHitTestRegion::CloseButton,
                   WithoutTopResizeBorder(strip.closeButtonRect, tokens.resizeBorder));

    const std::int32_t buttonY = tokens.resizeBorder;
    const std::int32_t buttonHeight = titleBar.height - tokens.resizeBorder;
    AddHitTestRect(provider, platform::WindowHitTestRegion::Caption, 0, buttonY, captionWidth,
                   buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client, captionWidth, buttonY,
                   buttonStrip.x - captionWidth, buttonHeight);
    return provider;
}

auto EditorChromeController::SubmitHitTestProvider(platform::Window& window,
                                                   platform::WindowHitTestProvider provider)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController is not initialized");
    }
    if (chromeMode_ != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }
    auto submitted = window.SetHitTestProvider(std::move(provider));
    if (submitted.IsErr()) {
        return Result<void>::Err(submitted.GetError(),
                                 "EditorChromeController hit-test provider: " +
                                     std::string(submitted.GetMessage()));
    }
    return Result<void>::Ok();
}

auto EditorChromeController::Minimize(platform::Window& window) -> Result<void> {
    return window.Minimize();
}

auto EditorChromeController::MaximizeOrRestore(platform::Window& window) -> Result<void> {
    return window.MaximizeOrRestore();
}

auto EditorChromeController::RequestClose(platform::Window& window) -> Result<void> {
    return window.RequestClose();
}

auto EditorChromeController::CaptureSettings(platform::Window& window) const
    -> Result<editor_framework::EditorWindowSettings> {
    editor_framework::EditorWindowSettings settings{};
    settings.chromeMode = chromeMode_;

    auto placement = window.GetPlacement();
    if (placement.IsErr()) {
        return Result<editor_framework::EditorWindowSettings>::Err(
            placement.GetError(),
            "EditorChromeController placement capture: " + std::string(placement.GetMessage()));
    }
    settings.placement = placement.Unwrap();
    return Result<editor_framework::EditorWindowSettings>::Ok(std::move(settings));
}

auto EditorChromeController::ChromeMode() const noexcept -> platform::WindowChromeMode {
    return chromeMode_;
}

bool EditorChromeController::IsInitialized() const noexcept {
    return initialized_;
}

} // namespace duct::editor
