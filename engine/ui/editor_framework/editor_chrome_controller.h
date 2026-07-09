#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <cstdint>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor {

struct EditorChromeLayoutTokens {
    std::int32_t titleBarHeight = 32;
    std::int32_t resizeBorder = 6;
    std::int32_t buttonWidth = 46;
    std::int32_t dragWidth = 220;
};

class EditorChromeController {
  public:
    [[nodiscard]] auto Initialize(platform::Window& window,
                                  const editor_framework::EditorWindowSettings& settings)
        -> Result<void>;

    [[nodiscard]] auto SubmitHitTestProvider(platform::Window& window,
                                             platform::WindowHitTestProvider provider)
        -> Result<void>;

    [[nodiscard]] static auto ValidateLayoutTokens(const EditorChromeLayoutTokens& tokens)
        -> Result<void>;

    [[nodiscard]] auto SetLayoutTokens(const EditorChromeLayoutTokens& tokens) -> Result<void>;
    [[nodiscard]] auto LayoutTokens() const noexcept -> const EditorChromeLayoutTokens&;

    [[nodiscard]] auto
    BuildHitTestProvider(std::uint32_t logicalWidth,
                         const editor_widgets::DuctWindowChromeButtonStripResult& strip) const
        -> Result<platform::WindowHitTestProvider>;

    // When ui is provided, draws product chrome (logo/wordmark/SVG buttons + bar).
    // Geometry/hit-test still work when ui is null (tests / early frames).
    [[nodiscard]] auto SubmitCustomChromeFrame(platform::Window& window,
                                               const ui_runtime::UiDrawContext* ui = nullptr)
        -> Result<void>;

    [[nodiscard]] auto Minimize(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestore(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto RequestClose(platform::Window& window) -> Result<void>;

    [[nodiscard]] auto CaptureSettings(platform::Window& window) const
        -> Result<editor_framework::EditorWindowSettings>;

    [[nodiscard]] auto ChromeMode() const noexcept -> platform::WindowChromeMode;
    [[nodiscard]] bool IsInitialized() const noexcept;

  private:
    platform::WindowChromeMode chromeMode_ = platform::WindowChromeMode::NativeDecorated;
    EditorChromeLayoutTokens layoutTokens_{};
    bool initialized_ = false;
};

} // namespace duct::editor
