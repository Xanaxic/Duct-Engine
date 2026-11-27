#include "editor-app/app/product/composition/editor_product_chrome.h"

#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/workspace/editor_workspace_state.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

auto ProjectStatusBarFeedback(StatusBarModel model, std::string_view operationFeedback,
                              std::string_view assetDiagnostic) noexcept -> StatusBarModel {
    model.message = operationFeedback.empty() ? assetDiagnostic : operationFeedback;
    return model;
}

namespace product_surface_detail {

namespace {

constexpr float kPrimaryDividerX = 167.0F;
constexpr float kPrimaryContentX = 177.0F;

} // namespace

namespace {

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::Color {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

} // namespace

[[nodiscard]] auto BuildProductPalette(const ProductResolvedStyle& style)
    -> Result<ProductPalette> {
    ProductPalette palette{};
    const auto assign = [&](dgui::Color& target, ui_theme::ColorRole role) -> Result<void> {
        DUCT_TRY_ASSIGN(target, style.Color(role));
        return Result<void>::Ok();
    };
    DUCT_TRY(assign(palette.chrome, ui_theme::ColorRole::SurfaceChrome));
    DUCT_TRY(assign(palette.canvas, ui_theme::ColorRole::SurfaceCanvas));
    DUCT_TRY(assign(palette.browser, ui_theme::ColorRole::SurfacePreview));
    DUCT_TRY(assign(palette.panel, ui_theme::ColorRole::SurfacePanel));
    DUCT_TRY(assign(palette.contextToolbar, ui_theme::ColorRole::SurfaceMetadata));
    DUCT_TRY(assign(palette.toolbar, ui_theme::ColorRole::SurfaceToolbar));
    DUCT_TRY(assign(palette.raised, ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY(assign(palette.raisedHover, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY(assign(palette.control, ui_theme::ColorRole::SurfaceControl));
    DUCT_TRY(assign(palette.controlHover, ui_theme::ColorRole::SurfaceControlHover));
    DUCT_TRY(assign(palette.inset, ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY(assign(palette.thumbnail, ui_theme::ColorRole::SurfaceThumbnail));
    DUCT_TRY(assign(palette.popup, ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY(assign(palette.border, ui_theme::ColorRole::Border));
    DUCT_TRY(assign(palette.borderStrong, ui_theme::ColorRole::BorderStrong));
    DUCT_TRY(assign(palette.divider, ui_theme::ColorRole::Divider));
    DUCT_TRY(assign(palette.text, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY(assign(palette.textSecondary, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY(assign(palette.textMuted, ui_theme::ColorRole::TextDisabled));
    DUCT_TRY(assign(palette.textOnAccent, ui_theme::ColorRole::TextOnAccent));
    DUCT_TRY(assign(palette.accent, ui_theme::ColorRole::Accent));
    DUCT_TRY(assign(palette.accentHigh, ui_theme::ColorRole::AccentHovered));
    DUCT_TRY(assign(palette.accentBorder, ui_theme::ColorRole::AccentActive));
    DUCT_TRY(assign(palette.surfaceActive, ui_theme::ColorRole::SurfaceActive));
    DUCT_TRY(assign(palette.surfaceSelected, ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY(assign(palette.shadow, ui_theme::ColorRole::NavigationShadow));
    DUCT_TRY(assign(palette.info, ui_theme::ColorRole::Info));
    DUCT_TRY(assign(palette.success, ui_theme::ColorRole::Success));
    DUCT_TRY(assign(palette.warning, ui_theme::ColorRole::Warning));
    DUCT_TRY(assign(palette.error, ui_theme::ColorRole::Error));
    DUCT_TRY(assign(palette.dangerHover, ui_theme::ColorRole::DangerHovered));
    DUCT_TRY(assign(palette.gizmoX, ui_theme::ColorRole::GizmoX));
    DUCT_TRY(assign(palette.gizmoY, ui_theme::ColorRole::GizmoY));
    DUCT_TRY(assign(palette.gizmoZ, ui_theme::ColorRole::GizmoZ));
    return Result<ProductPalette>::Ok(palette);
}

[[nodiscard]] auto ToDguiRect(const workspace::LogicalRect& rect) noexcept -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> ContextToolbarStyle {
    return {.background = palette.contextToolbar,
            .dividerBase = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .surfaceSelected = palette.surfaceSelected};
}

namespace {

[[nodiscard]] auto BuildStatusBarStyle(const ProductPalette& palette) noexcept -> StatusBarStyle {
    return {.chrome = palette.chrome,
            .borderStrong = palette.borderStrong,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .textSubdued = Srgb(130, 138, 140),
            .textStandard = Srgb(170, 177, 179),
            .textStrong = Srgb(190, 197, 199),
            .success = palette.success,
            .warning = palette.warning,
            .error = palette.error};
}

} // namespace

[[nodiscard]] auto BuildChromeGeometry(float width, float titleBarHeight, float uiScale,
                                       dgui::Vec2 origin) noexcept -> ProductChromeGeometry {
    const float primaryDividerX = origin.x + kPrimaryDividerX * uiScale;
    const float primaryContentX = origin.x + kPrimaryContentX * uiScale;
    const float buttonWidth = 46.0F * uiScale;
    const float right = origin.x + width;
    const float bottom = origin.y + titleBarHeight;
    const float closeX = right - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectX = minimizeX - 168.0F * uiScale;
    return {
        .origin = origin,
        .primaryDividerX = primaryDividerX,
        .primaryContentX = primaryContentX,
        .brand = {.min = origin, .max = {primaryDividerX, bottom}},
        .menus = {.min = {primaryDividerX, origin.y}, .max = {primaryContentX, bottom}},
        .project = {.min = {projectX, origin.y + 6.0F * uiScale},
                    .max = {projectX + 160.0F * uiScale, origin.y + 38.0F * uiScale}},
        .minimize = {.min = {minimizeX, origin.y}, .max = {maximizeX, bottom}},
        .maximize = {.min = {maximizeX, origin.y}, .max = {closeX, bottom}},
        .close = {.min = {closeX, origin.y}, .max = {right, bottom}},
    };
}

namespace {

[[nodiscard]] auto ToChromeRect(const dgui::Rect& rect) noexcept -> platform::WindowChromeRect {
    return {.x = static_cast<std::int32_t>(rect.min.x),
            .y = static_cast<std::int32_t>(rect.min.y),
            .width = static_cast<std::int32_t>(rect.Width()),
            .height = static_cast<std::int32_t>(rect.Height())};
}

void AddHitRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                  const dgui::Rect& rect) {
    if (dgui::IsFiniteNonEmptyRect(rect)) {
        provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
    }
}

} // namespace

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, ChromeController& chrome,
                                       float width, const ProductChromeGeometry& geometry,
                                       float uiScale) -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }
    const float resize = 6.0F * uiScale;
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = static_cast<std::int32_t>(std::round(geometry.close.max.y));
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft,
                 {.min = {0.0F, 0.0F}, .max = {resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
                 {.min = {width - resize, 0.0F}, .max = {width, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTop,
                 {.min = {resize, 0.0F}, .max = {width - resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddHitRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddHitRegion(provider, platform::WindowHitTestRegion::Caption,
                 {.min = {0.0F, resize}, .max = {width, geometry.close.max.y}});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

namespace {

[[nodiscard]] auto DrawCenteredText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                    const dgui::Rect& rect, std::string_view text,
                                    dgui::Color color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
    return canvas.AddText(font,
                          {.x = rect.min.x + (rect.Width() - size.x) * 0.5F,
                           .y = rect.min.y + (rect.Height() - size.y) * 0.5F},
                          color, text);
}

[[nodiscard]] auto DrawLeftText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                const dgui::Rect& rect, std::string_view text, dgui::Color color,
                                float inset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
    return canvas.AddText(
        font, {.x = rect.min.x + inset, .y = rect.min.y + (rect.Height() - size.y) * 0.5F}, color,
        text);
}

} // namespace

[[nodiscard]] auto ResolveChromeInteractions(const dgui::Context& context, dgui::Canvas& canvas,
                                             const ProductChromeGeometry& geometry,
                                             const ProductTypography& typography,
                                             ui_runtime::LayoutScale layoutScale,
                                             bool interactionEnabled)
    -> Result<ProductChromeInteractions> {
    ProductChromeInteractions result;
    DUCT_TRY_ASSIGN(result.project, canvas.HitTarget({.id = {.value = "editor.chrome.project"},
                                                      .rect = geometry.project,
                                                      .disabled = !interactionEnabled}));
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(context));
    const float scale = layoutScale.Value();
    const float gap = 8.0F * scale;
    const float height = 24.0F * scale;
    const float padding = 6.0F * scale;
    const float y = geometry.menus.min.y + (geometry.menus.Height() - height) * 0.5F;
    float x = geometry.primaryContentX;
    std::optional<std::size_t> openIndex;
    std::optional<std::size_t> hoveredIndex;
    std::optional<std::size_t> clickedIndex;
    for (const auto& menu : kMainCommandMenus) {
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(typography.panelTitle, menu.label));
        ChromeMenuChip chip{
            .menu = &menu,
            .popupId = "editor.product.main_menu." + std::string(menu.label) + ".popup",
            .rect = {.min = {x, y}, .max = {x + size.x + padding * 2.0F, y + height}},
        };
        DUCT_TRY_ASSIGN(chip.open, dgui::IsPopupOpen(context, chip.popupId));
        DUCT_TRY_ASSIGN(auto hit, canvas.HitTarget({.id = {.value = chip.popupId + ".trigger"},
                                                    .rect = chip.rect,
                                                    .disabled = !interactionEnabled}));
        chip.hovered = interactionEnabled && input.pointerHoverAllowed &&
                       input.pointerPositionValid &&
                       dgui::ContainsPoint(chip.rect, input.pointerPosition);
        const auto index = result.menus.size();
        if (chip.open) {
            openIndex = index;
        }
        if (chip.hovered) {
            hoveredIndex = index;
        }
        if (hit.pressed) {
            clickedIndex = index;
        }
        x = chip.rect.max.x + gap;
        result.menus.push_back(std::move(chip));
    }
    // Native popup arbitration blocks background hit items; the open menu's chips still own
    // their catalog-approved geometric hover and click regions.
    if (openIndex.has_value() && hoveredIndex.has_value() && input.primaryPointerReleased) {
        clickedIndex = hoveredIndex;
    }
    const auto target = clickedIndex.has_value() ? clickedIndex
                        : openIndex.has_value()  ? hoveredIndex
                                                 : std::nullopt;
    if (target.has_value()) {
        const bool toggleClosed = clickedIndex == openIndex && clickedIndex.has_value();
        if (openIndex.has_value() && (*target != *openIndex || toggleClosed)) {
            DUCT_TRY(dgui::ClosePopup(context, result.menus[*openIndex].popupId));
            result.menus[*openIndex].open = false;
        }
        if (!toggleClosed) {
            auto& chip = result.menus[*target];
            chip.openRequested = !chip.open;
            chip.open = true;
        }
    }
    return Result<ProductChromeInteractions>::Ok(std::move(result));
}

[[nodiscard]] auto DrawProductChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                     const ProductChromeGeometry& geometry,
                                     const ProductChromeInteractions& interaction,
                                     const ProductPalette& palette,
                                     const ProductTypography& typography,
                                     std::string_view documentLabel, std::string_view projectLabel,
                                     bool maximized, ui_runtime::LayoutScale layoutScale,
                                     bool interactionEnabled) -> Result<ProductWindowAction> {
    const float uiScale = layoutScale.Value();
    DUCT_TRY(canvas.AddRectFilled(geometry.origin, geometry.close.max, palette.chrome));
    if (interaction.project.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max,
                                      palette.controlHover, 1.5F * uiScale));
    } else {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max, palette.control,
                                      1.5F * uiScale));
    }
    DUCT_TRY(canvas.AddRect(geometry.project.min, geometry.project.max,
                            dgui::WithAlpha(palette.border, 170), 1.5F * uiScale));

    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctLogo,
        {geometry.origin.x + 7.0F * uiScale, geometry.origin.y + 10.0F * uiScale},
        {geometry.origin.x + 31.0F * uiScale, geometry.origin.y + 34.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctEditorWordmark,
        {geometry.origin.x + 38.0F * uiScale, geometry.origin.y + 13.0F * uiScale},
        {geometry.origin.x + 158.0F * uiScale, geometry.origin.y + 31.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(editor_widgets::DrawCompactDivider(
        canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                 .position = geometry.primaryDividerX,
                 .start = geometry.origin.y,
                 .end = geometry.close.max.y,
                 .baseColor = palette.chrome}));
    const float chipRadius = 3.0F * uiScale;
    for (const auto& chip : interaction.menus) {
        if (chip.open) {
            DUCT_TRY(canvas.AddRectFilled(chip.rect.min, chip.rect.max, palette.surfaceActive,
                                          chipRadius));
        } else if (chip.hovered) {
            DUCT_TRY(canvas.AddRectFilled(chip.rect.min, chip.rect.max, palette.controlHover,
                                          chipRadius));
        }
        DUCT_TRY(DrawCenteredText(canvas, typography.panelTitle, chip.rect, chip.menu->label,
                                  palette.textSecondary));
    }
    const float documentLeft = interaction.menus.back().rect.max.x + 8.0F * uiScale;
    const float documentRight = geometry.project.min.x - 8.0F * uiScale;
    if (documentRight > documentLeft) {
        const auto& font = typography.chromeTitle;
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, documentLabel));
        const float centeredX = (geometry.origin.x + geometry.close.max.x - size.x) * 0.5F;
        // Keep the window-centered title within the space left by the measured menu and project.
        const float x =
            std::clamp(centeredX, documentLeft, std::max(documentLeft, documentRight - size.x));
        DUCT_TRY_ASSIGN(auto clip,
                        canvas.BeginClipScope({.min = {documentLeft, geometry.origin.y},
                                               .max = {documentRight, geometry.close.max.y},
                                               .intersect = true}));
        DUCT_TRY(canvas.AddText(
            font, {.x = x, .y = (geometry.origin.y + geometry.close.max.y - size.y) * 0.5F},
            palette.textSecondary, documentLabel));
        DUCT_TRY(clip.End());
    }
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorProject,
        {geometry.project.min.x + 9.0F * uiScale, geometry.project.min.y + 8.0F * uiScale},
        {geometry.project.min.x + 25.0F * uiScale, geometry.project.min.y + 24.0F * uiScale},
        interaction.project.hovered ? palette.accentHigh : palette.accent));
    DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, geometry.project, projectLabel,
                          palette.text, 31.0F * uiScale));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorChevronDown,
        {geometry.project.max.x - 20.0F * uiScale, geometry.project.min.y + 10.0F * uiScale},
        {geometry.project.max.x - 8.0F * uiScale, geometry.project.min.y + 22.0F * uiScale},
        interaction.project.hovered ? palette.text : palette.textSecondary));

    const auto drawWindowButton = [&](std::string_view id, const dgui::Rect& rect,
                                      editor_widgets::WindowChromeButtonRole role) -> Result<bool> {
        DUCT_TRY_ASSIGN(auto button,
                        editor_widgets::WindowChromeButton(
                            context, canvas,
                            {.id = {.value = id},
                             .rect = rect,
                             .kind = editor_widgets::WindowChromeButtonKind::MainWindow,
                             .role = role,
                             .maximized = maximized,
                             .interactionEnabled = interactionEnabled,
                             .scale = layoutScale}));
        return Result<bool>::Ok(button.pressed);
    };
    DUCT_TRY_ASSIGN(const bool minimize,
                    drawWindowButton("editor.chrome.minimize", geometry.minimize,
                                     editor_widgets::WindowChromeButtonRole::Minimize));
    DUCT_TRY_ASSIGN(const bool maximize,
                    drawWindowButton("editor.chrome.maximize", geometry.maximize,
                                     editor_widgets::WindowChromeButtonRole::ToggleMaximize));
    DUCT_TRY_ASSIGN(const bool close,
                    drawWindowButton("editor.chrome.close", geometry.close,
                                     editor_widgets::WindowChromeButtonRole::Close));

    if (minimize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Minimize);
    }
    if (maximize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::ToggleMaximize);
    }
    if (close) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Close);
    }
    return Result<ProductWindowAction>::Ok(ProductWindowAction::None);
}

[[nodiscard]] auto DrawStatusBar(dgui::Canvas& canvas, const dgui::Rect& rect,
                                 const ProductFrameView& frame, WorkspacePage activePage,
                                 const ProductTypography& typography, const ProductPalette& palette,
                                 ui_runtime::LayoutScale layoutScale,
                                 std::string_view operationFeedback,
                                 std::string_view assetDiagnostic, const LightingBake* lighting)
    -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    const std::string selected =
        std::to_string(frame.selectedEntities.size()) +
        (frame.selectedEntities.size() == 1 ? " Object Selected" : " Objects Selected");
    const std::string tool = "Tool: " + std::string(frame.activeToolName);
    std::string workspace = "Workspace: Scene";
    if (activePage == WorkspacePage::Materials) {
        workspace = "Workspace: Materials";
    } else if (activePage == WorkspacePage::Animation) {
        workspace = "Workspace: Animation";
    } else if (activePage == WorkspacePage::Profiler) {
        workspace = "Workspace: Profiler";
    }
    std::vector left{StatusBarSegmentModel{.stableId = "status.selection",
                                           .label = selected,
                                           .tone = StatusBarTextTone::Secondary},
                     StatusBarSegmentModel{.stableId = "status.tool",
                                           .label = tool,
                                           .tone = StatusBarTextTone::Muted}};
    std::string lightingLabel;
    if (lighting) {
        const auto text = lighting->StatusText();
        if (!text.empty()) {
            lightingLabel = "Lighting: " + text;
            left.push_back({.stableId = "status.lighting",
                            .label = lightingLabel,
                            .tone = lighting->ActivityText().empty()
                                        ? StatusBarTextTone::Muted
                                        : StatusBarTextTone::Secondary});
        }
    }
    const std::array right{StatusBarSegmentModel{.stableId = "status.document",
                                                 .label = frame.activeDocumentName,
                                                 .tone = StatusBarTextTone::Standard},
                           StatusBarSegmentModel{.stableId = "status.workspace",
                                                 .label = workspace,
                                                 .tone = StatusBarTextTone::Muted}};
    const bool ready = frame.viewportDiagnostic == ViewportPreviewDiagnosticState::Ready;
    const std::string_view readiness =
        ready ? std::string_view{"Editor Ready"}
              : (frame.viewportDiagnosticMessage.empty() ? std::string_view{"Viewport unavailable"}
                                                         : frame.viewportDiagnosticMessage);
    return ::duct::editor::DrawStatusBar(
        canvas,
        {.layout = {.rect = rect, .topBorderY = std::floor(rect.min.y)},
         .model = ProjectStatusBarFeedback({.leftSegments = left,
                                            .rightSegments = right,
                                            .readinessLabel = readiness,
                                            .readinessTone = ready ? StatusBarReadinessTone::Ready
                                                                   : StatusBarReadinessTone::Error},
                                           operationFeedback, assetDiagnostic),
         .fonts = {.body = typography.body, .annotation = typography.annotation},
         .style = BuildStatusBarStyle(palette),
         .uiScale = layoutScale});
}

} // namespace product_surface_detail

} // namespace duct::editor
