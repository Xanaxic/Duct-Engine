#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_widgets/duct_tool_window_chrome.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>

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

struct EditorManagedWindowChromeState {
    platform::WindowId windowId;
    platform::WindowChromeMode mode = platform::WindowChromeMode::NativeDecorated;
    platform::WindowChromeCapabilities capabilities{};
};

class IEditorManagedWindowPlatform {
  public:
    virtual ~IEditorManagedWindowPlatform() = default;

    [[nodiscard]] virtual auto QueryPlatformViewport(dgui::DguiPlatformViewportId viewport) const
        -> Result<dgui::DguiPlatformViewportInfo> = 0;
    [[nodiscard]] virtual auto
    ConfigureToolWindow(dgui::DguiPlatformViewportId viewport,
                        const platform::WindowSizeConstraints& sizeConstraints)
        -> Result<platform::WindowChromeCapabilities> = 0;
    [[nodiscard]] virtual auto SubmitHitTestProvider(dgui::DguiPlatformViewportId viewport,
                                                     platform::WindowHitTestProvider provider)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto Minimize(dgui::DguiPlatformViewportId viewport) -> Result<void> = 0;
    [[nodiscard]] virtual auto MaximizeOrRestore(dgui::DguiPlatformViewportId viewport)
        -> Result<void> = 0;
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

    [[nodiscard]] auto RegisterManagedWindow(const EditorManagedWindowChromeState& state)
        -> Result<void>;
    [[nodiscard]] auto UnregisterManagedWindow(platform::WindowId window) -> Result<void>;
    [[nodiscard]] auto ManagedWindowState(platform::WindowId window) const
        -> Result<EditorManagedWindowChromeState>;

    [[nodiscard]] auto
    BuildHitTestProvider(std::uint32_t logicalWidth,
                         const editor_widgets::DuctWindowChromeButtonStripResult& strip) const
        -> Result<platform::WindowHitTestProvider>;
    [[nodiscard]] auto BuildHitTestProvider(
        std::uint32_t logicalWidth, std::uint32_t logicalHeight,
        const editor_widgets::DuctToolWindowChromeLayout& layout,
        std::span<const editor_widgets::DuctWindowChromeRect> interactiveChromeRects = {}) const
        -> Result<platform::WindowHitTestProvider>;

    [[nodiscard]] auto SubmitCustomChromeFrame(dgui::DguiFrame& frame, platform::Window& window)
        -> Result<void>;

    [[nodiscard]] auto Minimize(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestore(platform::Window& window) -> Result<void>;
    [[nodiscard]] auto RequestClose(platform::Window& window) -> Result<void>;

    [[nodiscard]] auto CaptureSettings(platform::Window& window) const
        -> Result<editor_framework::EditorWindowSettings>;

    [[nodiscard]] auto ChromeMode() const noexcept -> platform::WindowChromeMode;
    [[nodiscard]] bool IsInitialized() const noexcept;

  private:
    struct WindowIdHasher {
        [[nodiscard]] auto operator()(platform::WindowId id) const noexcept -> std::size_t {
            return platform::Hash(id);
        }
    };

    EditorChromeLayoutTokens layoutTokens_{};
    std::unordered_map<platform::WindowId, EditorManagedWindowChromeState, WindowIdHasher>
        managedWindows_;
    std::optional<platform::WindowId> primaryWindow_;
};

} // namespace duct::editor
