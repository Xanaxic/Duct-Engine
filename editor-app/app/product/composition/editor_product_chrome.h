#pragma once

#include "editor-app/app/product/editor_product_style_sheet.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor {

namespace workspace {
struct LogicalRect;
}
class ChromeController;
class LightingBake;
struct CommandMenuDescription;
struct ContextToolbarStyle;
struct ProductFrameView;
enum class WorkspacePage : std::uint8_t;

namespace product_surface_detail {

enum class ProductWindowAction : std::uint8_t {
    None,
    Minimize,
    ToggleMaximize,
    Close,
};

struct ProductChromeGeometry {
    dgui::Vec2 origin{};
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
    dgui::Rect brand{};
    dgui::Rect menus{};
    dgui::Rect project{};
    dgui::Rect minimize{};
    dgui::Rect maximize{};
    dgui::Rect close{};
};

struct ChromeMenuChip {
    const CommandMenuDescription* menu = nullptr;
    std::string popupId;
    dgui::Rect rect;
    bool hovered = false;
    bool open = false;
    bool openRequested = false;
};

struct ProductChromeInteractions {
    dgui::HitTargetResult project{};
    std::vector<ChromeMenuChip> menus;
};

[[nodiscard]] auto BuildProductPalette(const ProductResolvedStyle& style) -> Result<ProductPalette>;

[[nodiscard]] auto ToDguiRect(const workspace::LogicalRect& rect) noexcept -> dgui::Rect;

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> ContextToolbarStyle;

[[nodiscard]] auto BuildChromeGeometry(float width, float titleBarHeight, float uiScale,
                                       dgui::Vec2 origin) noexcept -> ProductChromeGeometry;

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, ChromeController& chrome,
                                       float width, const ProductChromeGeometry& geometry,
                                       float uiScale) -> Result<void>;

[[nodiscard]] auto ResolveChromeInteractions(const dgui::Context& context, dgui::Canvas& canvas,
                                             const ProductChromeGeometry& geometry,
                                             const ProductTypography& typography,
                                             ui_runtime::LayoutScale layoutScale,
                                             bool interactionEnabled)
    -> Result<ProductChromeInteractions>;

[[nodiscard]] auto DrawProductChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                     const ProductChromeGeometry& geometry,
                                     const ProductChromeInteractions& interaction,
                                     const ProductPalette& palette,
                                     const ProductTypography& typography,
                                     std::string_view documentLabel, std::string_view projectLabel,
                                     bool maximized, ui_runtime::LayoutScale layoutScale,
                                     bool interactionEnabled) -> Result<ProductWindowAction>;

[[nodiscard]] auto DrawStatusBar(dgui::Canvas& canvas, const dgui::Rect& rect,
                                 const ProductFrameView& frame, WorkspacePage activePage,
                                 const ProductTypography& typography, const ProductPalette& palette,
                                 ui_runtime::LayoutScale layoutScale,
                                 std::string_view operationFeedback,
                                 std::string_view assetDiagnostic, const LightingBake* lighting)
    -> Result<void>;

} // namespace product_surface_detail

} // namespace duct::editor
