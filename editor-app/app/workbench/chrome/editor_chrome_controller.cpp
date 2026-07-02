#include "editor_chrome_controller.h"

#include "engine/platform/window.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::int32_t kCustomChromeTitleBarHeight = 32;
constexpr std::int32_t kCustomChromeResizeBorder = 6;
constexpr std::int32_t kCustomChromeButtonWidth = 46;
constexpr std::int32_t kCustomChromeDragWidth = 220;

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

} // namespace

auto EditorChromeController::Initialize(platform::Window& window,
                                        const editor_framework::EditorWindowSettings& settings)
    -> Result<void> {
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

    auto strip =
        editor_widgets::DuctWindowChromeButtonStrip(editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = width,
            .titleBarHeight = kCustomChromeTitleBarHeight,
            .buttonWidth = kCustomChromeButtonWidth,
        });
    if (strip.IsErr()) {
        return Result<void>::Err(strip.GetError(), "EditorChromeController button strip: " +
                                                       std::string(strip.GetMessage()));
    }
    return SubmitHitTestProvider(window, BuildHitTestProvider(width));
}

auto EditorChromeController::BuildHitTestProvider(std::uint32_t logicalWidth) const
    -> platform::WindowHitTestProvider {
    const auto width = static_cast<std::int32_t>(logicalWidth);
    const std::int32_t buttonStripWidth = kCustomChromeButtonWidth * 3;
    const std::int32_t minButtonX = width - buttonStripWidth;
    const std::int32_t maxButtonX = width - (kCustomChromeButtonWidth * 2);
    const std::int32_t closeButtonX = width - kCustomChromeButtonWidth;
    const std::int32_t captionWidth = std::min(kCustomChromeDragWidth, std::max(0, minButtonX));

    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = kCustomChromeTitleBarHeight;
    provider.fallbackResizeBorder = kCustomChromeResizeBorder;
    provider.regions.reserve(10);

    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopLeft, 0, 0,
                   kCustomChromeResizeBorder, kCustomChromeResizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopRight,
                   width - kCustomChromeResizeBorder, 0, kCustomChromeResizeBorder,
                   kCustomChromeResizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTop, kCustomChromeResizeBorder, 0,
                   width - (kCustomChromeResizeBorder * 2), kCustomChromeResizeBorder);

    const std::int32_t buttonY = kCustomChromeResizeBorder;
    const std::int32_t buttonHeight = kCustomChromeTitleBarHeight - kCustomChromeResizeBorder;
    AddHitTestRect(provider, platform::WindowHitTestRegion::MinimizeButton, minButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::MaximizeButton, maxButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::CloseButton, closeButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);

    AddHitTestRect(provider, platform::WindowHitTestRegion::Caption, 0, buttonY, captionWidth,
                   buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client, captionWidth, buttonY,
                   minButtonX - captionWidth, buttonHeight);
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
