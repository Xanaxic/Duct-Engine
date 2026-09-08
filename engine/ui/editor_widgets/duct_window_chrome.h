#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>

namespace duct::editor_widgets {

struct WindowChromeButtonStripDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = 32;
    std::int32_t buttonWidth = 46;
    bool isMaximized = false;
};

struct WindowChromeRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct WindowChromeButtonStripResult {
    WindowChromeRect titleBarRect{};
    WindowChromeRect buttonStripRect{};
    WindowChromeRect minimizeButtonRect{};
    WindowChromeRect maximizeButtonRect{};
    WindowChromeRect closeButtonRect{};
};

enum class WindowChromeButtonKind : std::uint8_t {
    ProjectManager,
    MainWindow,
    ToolWindow,
};

enum class WindowChromeButtonRole : std::uint8_t {
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct WindowChromeButtonDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    WindowChromeButtonKind kind = WindowChromeButtonKind::ProjectManager;
    WindowChromeButtonRole role = WindowChromeButtonRole::Minimize;
    bool maximized = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct WindowChromeButtonResult {
    dgui::InteractionResult interaction{};
    bool pressed = false;
};

enum class WindowChromeAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct WindowChromeDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    WindowChromeButtonStripDesc strip{};
};

struct WindowChromeResult {
    WindowChromeAction action = WindowChromeAction::None;
    WindowChromeButtonStripResult geometry{};
};

[[nodiscard]] auto WindowChromeButtonStrip(const WindowChromeButtonStripDesc& desc)
    -> Result<WindowChromeButtonStripResult>;

[[nodiscard]] auto WindowChromeButton(const dgui::Context& context,
                                          dgui::Canvas& canvas,
                                          const WindowChromeButtonDesc& desc)
    -> Result<WindowChromeButtonResult>;

[[nodiscard]] auto WindowChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                    const WindowChromeDesc& desc)
    -> Result<WindowChromeResult>;

} // namespace duct::editor_widgets
