#include "editor_interactive_resize_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_frame.h"

#include <cmath>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] constexpr auto PackColor(platform::WindowChromeColor color) noexcept
    -> std::uint32_t {
    return static_cast<std::uint32_t>(color.r) | (static_cast<std::uint32_t>(color.g) << 8U) |
           (static_cast<std::uint32_t>(color.b) << 16U) |
           (static_cast<std::uint32_t>(color.a) << 24U);
}

} // namespace

auto EditorInteractiveResizeController::Initialize(platform::Window& window) -> Result<void> {
    if (initialized_) {
        return Result<void>::Ok();
    }
    auto framebuffer = window.GetFramebufferSize();
    if (framebuffer.IsErr()) {
        return Result<void>::Err(std::move(framebuffer).TakeError());
    }
    if (framebuffer.Unwrap().first == 0 || framebuffer.Unwrap().second == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Interactive resize requires a non-empty framebuffer",
                                 duct::ErrorSubsystem::Editor);
    }
    auto capabilities = window.GetChromeCapabilities();
    if (capabilities.IsErr()) {
        return Result<void>::Err(std::move(capabilities).TakeError());
    }

    latestExtent_ = FramebufferExtent{.width = framebuffer.Unwrap().first,
                                      .height = framebuffer.Unwrap().second};
    finalExtent_ = latestExtent_;
    presentationOwner_ = capabilities.Unwrap().interactiveResizePresentationOwner;
    initialized_ = true;
    return Result<void>::Ok();
}

void EditorInteractiveResizeController::Shutdown() noexcept {
    *this = EditorInteractiveResizeController{};
}

void EditorInteractiveResizeController::HandleEvent(const platform::Event& event) noexcept {
    switch (event.type) {
    case platform::EventType::WindowInteractiveResizeBegin:
        state_ = EditorInteractiveResizeState::InteractiveResize;
        finalExtent_ = {};
        break;
    case platform::EventType::WindowInteractiveResizeEnd:
        if (state_ == EditorInteractiveResizeState::InteractiveResize) {
            state_ = EditorInteractiveResizeState::AwaitingFinalPresent;
            finalExtent_ = latestExtent_;
        }
        break;
    case platform::EventType::WindowClose:
    case platform::EventType::Quit:
        Cancel();
        break;
    default:
        break;
    }
}

auto EditorInteractiveResizeController::OnFramebufferResized(std::uint32_t width,
                                                             std::uint32_t height) -> Result<void> {
    if (width == 0 || height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Interactive resize requires a non-empty framebuffer extent",
                                 duct::ErrorSubsystem::Editor);
    }
    latestExtent_ = FramebufferExtent{.width = width, .height = height};
    if (state_ == EditorInteractiveResizeState::AwaitingFinalPresent) {
        finalExtent_ = latestExtent_;
    }
    return Result<void>::Ok();
}

auto EditorInteractiveResizeController::DrawPresentation(dgui::DguiFrame& frame,
                                                         float dpiScale) const -> Result<void> {
    if (!initialized_ || !FreezesInteraction() ||
        presentationOwner_ != platform::WindowInteractiveResizePresentationOwner::ProductUi) {
        return Result<void>::Ok();
    }
    if (!std::isfinite(dpiScale) || dpiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Interactive resize presentation requires a finite DPI scale",
                                 duct::ErrorSubsystem::Editor);
    }
    return frame.DrawMainViewportResizePresentation(dgui::DguiMainViewportResizePresentationDesc{
        .label = platform::kInteractiveResizeLabel,
        .backgroundColor = PackColor(platform::kInteractiveResizeBackground),
        .labelColor = PackColor(platform::kInteractiveResizeLabelColor),
        .fontSizePx = platform::kInteractiveResizeLabelLogicalSize * dpiScale,
    });
}

void EditorInteractiveResizeController::NotifyPresentSucceeded(std::uint32_t width,
                                                               std::uint32_t height) noexcept {
    if (state_ != EditorInteractiveResizeState::AwaitingFinalPresent || !finalExtent_.IsValid()) {
        return;
    }
    if (FramebufferExtent{.width = width, .height = height} == finalExtent_) {
        state_ = EditorInteractiveResizeState::Idle;
        finalExtent_ = latestExtent_;
    }
}

void EditorInteractiveResizeController::Cancel() noexcept {
    state_ = EditorInteractiveResizeState::Idle;
    finalExtent_ = latestExtent_;
}

} // namespace duct::editor
