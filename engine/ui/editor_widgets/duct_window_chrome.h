#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>

namespace duct::editor_widgets {

struct DuctWindowChromeButtonStripDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = 32;
    std::int32_t buttonWidth = 46;
    bool isMaximized = false;
};

struct DuctWindowChromeRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DuctWindowChromeButtonStripResult {
    DuctWindowChromeRect titleBarRect{};
    DuctWindowChromeRect buttonStripRect{};
    DuctWindowChromeRect minimizeButtonRect{};
    DuctWindowChromeRect maximizeButtonRect{};
    DuctWindowChromeRect closeButtonRect{};
};

enum class DuctWindowChromeButtonKind : std::uint8_t {
    ProjectManager,
    MainWindow,
    SecondaryWindow,
};

enum class DuctWindowChromeButtonRole : std::uint8_t {
    Minimize,
    MaximizeOrRestore,
    ReturnAll,
    Close,
};

struct DuctWindowChromeButtonDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctWindowChromeButtonKind kind = DuctWindowChromeButtonKind::ProjectManager;
    DuctWindowChromeButtonRole role = DuctWindowChromeButtonRole::Minimize;
    bool maximized = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct DuctWindowChromeButtonResult {
    dgui::DguiInteractionResult interaction{};
    bool pressed = false;
};

enum class DuctWindowChromeAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct DuctWindowChromeDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctWindowChromeButtonStripDesc strip{};
};

struct DuctWindowChromeResult {
    DuctWindowChromeAction action = DuctWindowChromeAction::None;
    DuctWindowChromeButtonStripResult geometry{};
};

[[nodiscard]] auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult>;

[[nodiscard]] auto DuctWindowChromeButton(const dgui::DguiContext& context,
                                          dgui::DguiCanvas& canvas,
                                          const DuctWindowChromeButtonDesc& desc)
    -> Result<DuctWindowChromeButtonResult>;

[[nodiscard]] auto DuctWindowChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                    const DuctWindowChromeDesc& desc)
    -> Result<DuctWindowChromeResult>;

} // namespace duct::editor_widgets
