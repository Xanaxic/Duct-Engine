#include "engine/ui/editor_framework/editor_chrome_controller.h"

#include "engine/platform/window.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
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

[[nodiscard]] auto IsFiniteRect(const editor_widgets::DuctWindowChromeRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height);
}

[[nodiscard]] auto ValidateRectBounds(std::string_view name,
                                      const editor_widgets::DuctWindowChromeRect& rect,
                                      float maxWidth, float maxHeight) -> Result<void> {
    if (!IsFiniteRect(rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController hit-test strip has non-finite " +
                                     std::string(name),
                                 duct::ErrorSubsystem::Editor);
    }
    if (rect.width <= 0.0F || rect.height <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController hit-test strip requires positive " +
                                     std::string(name),
                                 duct::ErrorSubsystem::Editor);
    }
    if (rect.x < 0.0F || rect.y < 0.0F || rect.x + rect.width > maxWidth ||
        rect.y + rect.height > maxHeight) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController hit-test strip has out-of-bounds " +
                                     std::string(name),
                                 duct::ErrorSubsystem::Editor);
    }
    const auto chromeRect = ToChromeRect(rect);
    if (chromeRect.width <= 0 || chromeRect.height <= 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController hit-test strip has sub-pixel " +
                                     std::string(name),
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
ValidateButtonRectAfterTopResize(std::string_view name,
                                 const editor_widgets::DuctWindowChromeRect& rect,
                                 std::int32_t resizeBorder) -> Result<void> {
    const auto hitRect = WithoutTopResizeBorder(rect, resizeBorder);
    if (hitRect.width <= 0 || hitRect.height <= 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController hit-test strip button collapses after resize border: " +
                std::string(name),
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
ValidateHitTestStrip(std::uint32_t logicalWidth, const EditorChromeLayoutTokens& tokens,
                     const editor_widgets::DuctWindowChromeButtonStripResult& strip)
    -> Result<void> {
    if (logicalWidth == 0 ||
        logicalWidth > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController hit-test provider requires a valid logical width",
            duct::ErrorSubsystem::Editor);
    }
    auto tokenValidation = EditorChromeController::ValidateLayoutTokens(tokens);
    if (tokenValidation.IsErr()) {
        return tokenValidation;
    }

    if (!IsFiniteRect(strip.titleBarRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController hit-test strip has non-finite title bar",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto titleBar = ToChromeRect(strip.titleBarRect);
    const auto width = static_cast<std::int32_t>(logicalWidth);
    if (titleBar.x != 0 || titleBar.y != 0 || titleBar.width != width ||
        titleBar.height != tokens.titleBarHeight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController hit-test strip title bar does not match layout tokens",
            duct::ErrorSubsystem::Editor);
    }

    const float maxWidth = static_cast<float>(logicalWidth);
    const float maxHeight = static_cast<float>(tokens.titleBarHeight);
    const auto validate = [&](std::string_view name,
                              const editor_widgets::DuctWindowChromeRect& rect) -> Result<void> {
        return ValidateRectBounds(name, rect, maxWidth, maxHeight);
    };

    if (auto result = validate("title bar", strip.titleBarRect); result.IsErr()) {
        return result;
    }
    if (auto result = validate("button strip", strip.buttonStripRect); result.IsErr()) {
        return result;
    }
    if (auto result = validate("minimize button", strip.minimizeButtonRect); result.IsErr()) {
        return result;
    }
    if (auto result = validate("maximize button", strip.maximizeButtonRect); result.IsErr()) {
        return result;
    }
    if (auto result = validate("close button", strip.closeButtonRect); result.IsErr()) {
        return result;
    }
    const auto buttonStrip = ToChromeRect(strip.buttonStripRect);
    const auto validateInsideStrip =
        [&](std::string_view name,
            const editor_widgets::DuctWindowChromeRect& rect) -> Result<void> {
        const auto button = ToChromeRect(rect);
        if (button.x < buttonStrip.x || button.y < buttonStrip.y ||
            button.x + button.width > buttonStrip.x + buttonStrip.width ||
            button.y + button.height > buttonStrip.y + buttonStrip.height) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "EditorChromeController hit-test button is outside button strip: " +
                    std::string(name),
                duct::ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    };
    if (auto result = validateInsideStrip("minimize button", strip.minimizeButtonRect);
        result.IsErr()) {
        return result;
    }
    if (auto result = validateInsideStrip("maximize button", strip.maximizeButtonRect);
        result.IsErr()) {
        return result;
    }
    if (auto result = validateInsideStrip("close button", strip.closeButtonRect); result.IsErr()) {
        return result;
    }
    if (auto result = ValidateButtonRectAfterTopResize("minimize button", strip.minimizeButtonRect,
                                                       tokens.resizeBorder);
        result.IsErr()) {
        return result;
    }
    if (auto result = ValidateButtonRectAfterTopResize("maximize button", strip.maximizeButtonRect,
                                                       tokens.resizeBorder);
        result.IsErr()) {
        return result;
    }
    if (auto result = ValidateButtonRectAfterTopResize("close button", strip.closeButtonRect,
                                                       tokens.resizeBorder);
        result.IsErr()) {
        return result;
    }
    return Result<void>::Ok();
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
            "EditorChromeController layout tokens require positive title/button metrics",
            duct::ErrorSubsystem::Editor);
    }
    if (tokens.resizeBorder < 0 || tokens.resizeBorder >= tokens.titleBarHeight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorChromeController layout tokens require resize border within title bar",
            duct::ErrorSubsystem::Editor);
    }
    if (tokens.dragWidth < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController layout tokens require non-negative drag",
                                 duct::ErrorSubsystem::Editor);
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
        return duct::PropagateError(std::move(mode).TakeError(),
                                    "EditorChromeController chrome mode");
    }

    if (settings.placement.has_value()) {
        auto placement = window.SetPlacement(*settings.placement);
        if (placement.IsErr()) {
            return duct::PropagateError(std::move(placement).TakeError(),
                                        "EditorChromeController placement restore");
        }
    }

    chromeMode_ = settings.chromeMode;
    initialized_ = true;
    return Result<void>::Ok();
}

auto EditorChromeController::SubmitCustomChromeFrame(dgui::DguiFrame& frame,
                                                     platform::Window& window) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorChromeController is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (chromeMode_ != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }

    auto logicalSize = window.GetLogicalSize();
    if (logicalSize.IsErr()) {
        return duct::PropagateError(std::move(logicalSize).TakeError(),
                                    "EditorChromeController logical size");
    }

    const auto [width, height] = logicalSize.Unwrap();
    if (width == 0 || height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorChromeController requires a non-zero window size",
                                 duct::ErrorSubsystem::Editor);
    }
    auto maximized = window.IsMaximized();
    if (maximized.IsErr()) {
        return duct::PropagateError(std::move(maximized).TakeError(),
                                    "EditorChromeController maximized state");
    }

    auto stripResult =
        editor_widgets::DuctWindowChromeButtonStrip(editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = width,
            .titleBarHeight = layoutTokens_.titleBarHeight,
            .buttonWidth = layoutTokens_.buttonWidth,
            .isMaximized = maximized.Unwrap(),
        });
    if (stripResult.IsErr()) {
        return duct::PropagateError(std::move(stripResult).TakeError(),
                                    "EditorChromeController button strip");
    }
    const auto strip = stripResult.Unwrap();
    auto provider = BuildHitTestProvider(width, strip);
    if (provider.IsErr()) {
        return duct::PropagateError(std::move(provider).TakeError(),
                                    "EditorChromeController hit-test provider");
    }
    auto submitted = SubmitHitTestProvider(window, std::move(provider).Unwrap());
    if (submitted.IsErr()) {
        return submitted;
    }

    auto chromeWindow = dgui::DguiWindowScope::Begin(
        frame,
        dgui::DguiWindowDesc{.stableId = "duct.editor.chrome.overlay",
                             .title = "Window Controls",
                             .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
                             .overlayHeight = static_cast<float>(layoutTokens_.titleBarHeight),
                             .noSavedState = true,
                             .noBackground = true,
                             .noTitleBar = true,
                             .noCollapse = true,
                             .noResize = true,
                             .noMove = true,
                             .noBringToFront = true,
                             .noScrollbar = true,
                             .noScrollWithMouse = true,
                             .noWindowPadding = true});
    if (chromeWindow.IsErr()) {
        return duct::PropagateError(std::move(chromeWindow).TakeError(),
                                    "EditorChromeController chrome overlay");
    }
    auto overlay = std::move(chromeWindow).Unwrap();
    if (overlay.IsVisible()) {
        auto chrome = editor_widgets::DuctWindowChrome(
            frame, editor_widgets::DuctWindowChromeDesc{
                       .id = dgui::DguiId{.value = "duct.editor.chrome"},
                       .strip = editor_widgets::DuctWindowChromeButtonStripDesc{
                           .logicalWidth = width,
                           .titleBarHeight = layoutTokens_.titleBarHeight,
                           .buttonWidth = layoutTokens_.buttonWidth,
                           .isMaximized = maximized.Unwrap(),
                       }});
        if (chrome.IsErr()) {
            return duct::PropagateError(std::move(chrome).TakeError(),
                                        "EditorChromeController chrome draw");
        }
        Result<void> action = Result<void>::Ok();
        switch (chrome.Unwrap().action) {
        case editor_widgets::DuctWindowChromeAction::None:
            break;
        case editor_widgets::DuctWindowChromeAction::Minimize:
            action = Minimize(window);
            break;
        case editor_widgets::DuctWindowChromeAction::MaximizeOrRestore:
            action = MaximizeOrRestore(window);
            break;
        case editor_widgets::DuctWindowChromeAction::Close:
            action = RequestClose(window);
            break;
        }
        if (action.IsErr()) {
            return duct::PropagateError(std::move(action).TakeError(),
                                        "EditorChromeController action");
        }
    }
    return overlay.End();
}

auto EditorChromeController::BuildHitTestProvider(
    std::uint32_t logicalWidth,
    const editor_widgets::DuctWindowChromeButtonStripResult& strip) const
    -> Result<platform::WindowHitTestProvider> {
    const EditorChromeLayoutTokens& tokens = layoutTokens_;
    auto validation = ValidateHitTestStrip(logicalWidth, tokens, strip);
    if (validation.IsErr()) {
        return Result<platform::WindowHitTestProvider>::Err(std::move(validation).TakeError());
    }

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

    // Minimize/close are client-owned DGUI actions. The Windows maximize
    // rectangle deliberately remains native so HTMAXBUTTON preserves Snap Layout.
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client,
                   WithoutTopResizeBorder(strip.minimizeButtonRect, tokens.resizeBorder));
    AddHitTestRect(provider, platform::WindowHitTestRegion::MaximizeButton,
                   WithoutTopResizeBorder(strip.maximizeButtonRect, tokens.resizeBorder));
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client,
                   WithoutTopResizeBorder(strip.closeButtonRect, tokens.resizeBorder));

    const std::int32_t buttonY = tokens.resizeBorder;
    const std::int32_t buttonHeight = titleBar.height - tokens.resizeBorder;
    AddHitTestRect(provider, platform::WindowHitTestRegion::Caption, 0, buttonY, captionWidth,
                   buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client, captionWidth, buttonY,
                   buttonStrip.x - captionWidth, buttonHeight);
    return Result<platform::WindowHitTestProvider>::Ok(std::move(provider));
}

auto EditorChromeController::SubmitHitTestProvider(platform::Window& window,
                                                   platform::WindowHitTestProvider provider)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorChromeController is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (chromeMode_ != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }
    auto submitted = window.SetHitTestProvider(std::move(provider));
    if (submitted.IsErr()) {
        return duct::PropagateError(std::move(submitted).TakeError(),
                                    "EditorChromeController hit-test provider");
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
        return duct::PropagateError(std::move(placement).TakeError(),
                                    "EditorChromeController placement capture");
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
