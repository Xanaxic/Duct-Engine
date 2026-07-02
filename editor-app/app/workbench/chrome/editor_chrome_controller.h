#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <cstdint>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor {

class EditorChromeController {
  public:
    [[nodiscard]] auto Initialize(platform::Window& window,
                                  const editor_framework::EditorWindowSettings& settings)
        -> Result<void>;

    [[nodiscard]] auto SubmitHitTestProvider(platform::Window& window,
                                             platform::WindowHitTestProvider provider)
        -> Result<void>;

    [[nodiscard]] auto BuildHitTestProvider(
        std::uint32_t logicalWidth,
        const editor_widgets::DuctWindowChromeButtonStripResult& strip) const
        -> platform::WindowHitTestProvider;

    [[nodiscard]] auto SubmitCustomChromeFrame(platform::Window& window) -> Result<void>;

    [[nodiscard]] auto Minimize(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestore(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto RequestClose(platform::Window& window) -> Result<void>;

    [[nodiscard]] auto CaptureSettings(platform::Window& window) const
        -> Result<editor_framework::EditorWindowSettings>;

    [[nodiscard]] auto ChromeMode() const noexcept -> platform::WindowChromeMode;
    [[nodiscard]] bool IsInitialized() const noexcept;

  private:
    platform::WindowChromeMode chromeMode_ = platform::WindowChromeMode::NativeDecorated;
    bool initialized_ = false;
};

} // namespace duct::editor
