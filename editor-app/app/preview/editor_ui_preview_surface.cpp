#include "editor_ui_preview_surface.h"

#include "editor_ui_preview_divider.h"
#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_relief.h"
#include "editor_ui_preview_scale.h"
#include "editor_ui_preview_session.h"
#include "editor_ui_preview_typography.h"
#include "editor_ui_preview_workspace.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct PreviewChromePalette {
    math::float4 shadowLinear{};
    dgui::DguiColor background = 0;
    dgui::DguiColor globalToolbar = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor secondary = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHovered = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor dangerHover = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor error = 0;
};

struct PreviewChromeGeometry {
    EditorUiPreviewRect brand;
    EditorUiPreviewRect menus;
    EditorUiPreviewRect document;
    EditorUiPreviewRect project;
    EditorUiPreviewRect minimize;
    EditorUiPreviewRect maximize;
    EditorUiPreviewRect close;
};

constexpr float kEditorShellPrimaryDividerX = 167.0F;
constexpr float kEditorShellPrimaryContentX = 177.0F;

[[nodiscard]] auto ToMin(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto ToMax(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiRect {
    return {.min = ToMin(rect), .max = ToMax(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto PackSrgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                            std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto ToChromeRect(const EditorUiPreviewRect& rect) noexcept
    -> platform::WindowChromeRect {
    return {
        .x = static_cast<std::int32_t>(rect.x),
        .y = static_cast<std::int32_t>(rect.y),
        .width = static_cast<std::int32_t>(rect.width),
        .height = static_cast<std::int32_t>(rect.height),
    };
}

void AddRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
               const EditorUiPreviewRect& rect) {
    if (rect.width <= 0.0F || rect.height <= 0.0F) {
        return;
    }
    provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
}

[[nodiscard]] auto BuildChromeGeometry(float width, float uiScale) noexcept
    -> PreviewChromeGeometry {
    const float buttonWidth = 46.0F * uiScale;
    const float height = 44.0F * uiScale;
    const float closeX = width - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectWidth = 160.0F * uiScale;
    const float projectX = minimizeX - projectWidth - 8.0F * uiScale;
    const float documentWidth = 360.0F * uiScale;
    const float documentX = (width - documentWidth) * 0.5F;
    return {
        .brand = {0.0F, 0.0F, kEditorShellPrimaryDividerX * uiScale, height},
        .menus = {kEditorShellPrimaryDividerX * uiScale, 0.0F, 324.0F * uiScale, height},
        .document = {documentX, 0.0F, documentWidth, height},
        .project = {projectX, 6.0F * uiScale, projectWidth, 32.0F * uiScale},
        .minimize = {minimizeX, 0.0F, buttonWidth, height},
        .maximize = {maximizeX, 0.0F, buttonWidth, height},
        .close = {closeX, 0.0F, buttonWidth, height},
    };
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, EditorChromeController& chrome,
                                       float logicalWidth, const PreviewChromeGeometry& geometry)
    -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }

    const float resize = 6.0F * (geometry.brand.height / 44.0F);
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = static_cast<std::int32_t>(geometry.brand.height);
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft, {0.0F, 0.0F, resize, resize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
              {logicalWidth - resize, 0.0F, resize, resize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTop,
              {resize, 0.0F, logicalWidth - (resize * 2.0F), resize});
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddRegion(provider, platform::WindowHitTestRegion::Caption,
              {0.0F, resize, logicalWidth, geometry.brand.height - resize});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

[[nodiscard]] auto FillChromeRegion(dgui::DguiCanvas& canvas, const EditorUiPreviewRect& rect,
                                    dgui::DguiColor fill) -> Result<void> {
    return canvas.AddRectFilled(ToMin(rect), ToMax(rect), fill);
}

// Text sizes must come from this set only: the ImGui backend uses the legacy static
// font atlas (imgui_font_atlas.cpp does not advertise
// ImGuiBackendFlags_RendererHasTextures) and uploads it once at init, so an unbaked
// size rasterises glyphs that never reach the GPU. Each value has a matching entry in
// imgui_font_assets.cpp.
constexpr float kFontChromeTitle = 13.0F;
constexpr float kFontChromeLabel = 12.0F;
constexpr float kFontChromeAnnotation = 11.0F;

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto MeasureText(dgui::DguiCanvas& canvas,
                               const EditorUiPreviewTypography& typography, std::string_view text,
                               float fontSize, float uiScale) -> Result<dgui::DguiVec2> {
    const auto* font = typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<dgui::DguiVec2>::Err(ErrorCode::InvalidData,
                                           "Editor UI preview requested an unavailable font size",
                                           ErrorSubsystem::Editor);
    }
    return canvas.MeasureText(*font, fontSize * uiScale, text);
}

[[nodiscard]] auto DrawText(dgui::DguiCanvas& canvas, const EditorUiPreviewTypography& typography,
                            dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                            float fontSize, float uiScale) -> Result<void> {
    const auto* font = typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview requested an unavailable font size",
                                 ErrorSubsystem::Editor);
    }
    return canvas.AddText(*font, fontSize * uiScale,
                          SnapTextPosition(position, canvas.FramebufferScale()), color, text);
}

[[nodiscard]] auto DrawLabel(dgui::DguiCanvas& canvas, const EditorUiPreviewTypography& typography,
                             const EditorUiPreviewRect& rect, std::string_view text,
                             dgui::DguiColor color, float uiScale, float leftInset = 10.0F,
                             float fontSize = kFontChromeLabel) -> Result<void> {
    auto textSize = MeasureText(canvas, typography, text, fontSize, uiScale);
    if (textSize.IsErr()) {
        return Result<void>::Err(std::move(textSize).TakeError());
    }
    return DrawText(canvas, typography,
                    {.x = rect.x + leftInset * uiScale,
                     .y = rect.y + (rect.height - textSize.Unwrap().y) * 0.5F},
                    text, color, fontSize, uiScale);
}

[[nodiscard]] auto DrawCenteredLabel(dgui::DguiCanvas& canvas,
                                     const EditorUiPreviewTypography& typography,
                                     const EditorUiPreviewRect& rect, std::string_view text,
                                     dgui::DguiColor color, float uiScale,
                                     float fontSize = kFontChromeLabel) -> Result<void> {
    auto size = MeasureText(canvas, typography, text, fontSize, uiScale);
    if (size.IsErr()) {
        return Result<void>::Err(std::move(size).TakeError());
    }
    return DrawText(canvas, typography,
                    {.x = rect.x + (rect.width - size.Unwrap().x) * 0.5F,
                     .y = rect.y + (rect.height - size.Unwrap().y) * 0.5F},
                    text, color, fontSize, uiScale);
}

[[nodiscard]] auto ResolvePreviewChromePalette(dgui::DguiFrame& frame)
    -> Result<PreviewChromePalette> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<PreviewChromePalette>::Err(ErrorCode::InvalidData,
                                                 "Editor UI preview chrome requires theme tokens",
                                                 ErrorSubsystem::Editor);
    }

    PreviewChromePalette palette{};
    auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        auto color = ui_theme::TryColor(*ui->theme, role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = dgui::PackColor(color.Unwrap());
        return Result<void>::Ok();
    };
    std::array colorResults = {
        assign(palette.background, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.globalToolbar, ui_theme::UiColorRole::SurfacePanel),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(palette.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.accentHovered, ui_theme::UiColorRole::AccentHovered),
        assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered),
        assign(palette.success, ui_theme::UiColorRole::Success),
        assign(palette.error, ui_theme::UiColorRole::Error),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<PreviewChromePalette>::Err(std::move(result).TakeError());
        }
    }
    auto shadowLinear = ui_theme::TryColor(*ui->theme, ui_theme::UiColorRole::NavigationShadow);
    if (shadowLinear.IsErr()) {
        return Result<PreviewChromePalette>::Err(std::move(shadowLinear).TakeError());
    }
    palette.shadowLinear = shadowLinear.Unwrap();

    return Result<PreviewChromePalette>::Ok(palette);
}

[[nodiscard]] auto DrawAtlasIcon(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                 ui_theme::EditorIconRole role, const EditorUiPreviewRect& rect,
                                 dgui::DguiColor tint) -> Result<void> {
    const auto* ui = context.Ui();
    if (ui == nullptr || ui->icons == nullptr || !ui->icons->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview chrome requires the icon registry",
                                 ErrorSubsystem::Editor);
    }
    auto icon = ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const auto desc = icon.Unwrap();
    return canvas.AddImage(desc.texture, {.x = rect.x, .y = rect.y},
                           {.x = rect.x + rect.width, .y = rect.y + rect.height},
                           {.u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
                           tint);
}

[[nodiscard]] auto DrawToolbarSeparator(dgui::DguiCanvas& canvas, float x,
                                        const EditorUiPreviewRect& toolbar,
                                        dgui::DguiColor baseColor) -> Result<void> {
    for (const auto& band : preview_detail::BuildRecessedDivider(
             preview_detail::DividerOrientation::Vertical, x, toolbar.y + 8.0F,
             toolbar.y + toolbar.height - 8.0F, baseColor)) {
        auto drawn =
            canvas.AddRectFilled({band.minX, band.minY}, {band.maxX, band.maxY}, band.color);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    return Result<void>::Ok();
}

// Baked graphite icons carry their own shading and cannot be recoloured, so an
// icon reads its interactive state as a brightness lift rather than a hue shift.
// Keep their tints on the same authored-sRGB -> linear runtime path as the PM.
const dgui::DguiColor kBakedIconRest = PackSrgb(206, 206, 202);
const dgui::DguiColor kBakedIconActive = PackSrgb(242, 242, 238);

constexpr float kCommandButtonRounding = 1.5F;

[[nodiscard]] auto DrawCommandButtonSurface(dgui::DguiCanvas& canvas,
                                            const EditorUiPreviewRect& button, bool hovered,
                                            bool pressed, const PreviewChromePalette& palette)
    -> Result<void> {
    const auto min = ToMin(button);
    const auto max = ToMax(button);
    if (pressed) {
        return canvas.AddRectFilled(min, max, palette.inset, kCommandButtonRounding);
    }
    if (hovered) {
        return canvas.AddRectFilled(min, max, palette.raisedHover, kCommandButtonRounding);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
DrawGlobalToolbar(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                  const EditorUiPreviewRect& toolbar, const PreviewChromePalette& palette,
                  const EditorUiPreviewTypography& typography, EditorUiPreviewSurfaceState& state,
                  EditorUiPreviewScaleMode& scaleMode, float uiScale, bool interactionEnabled)
    -> Result<void> {
    auto toolbarFill = canvas.AddRectFilled(ToMin(toolbar), ToMax(toolbar), palette.globalToolbar);
    if (toolbarFill.IsErr()) {
        return toolbarFill;
    }
    const auto& context = frame.Context();

    const auto scaled = [uiScale](float value) noexcept { return value * uiScale; };
    const float buttonSize = scaled(28.0F);
    const float fileIconSize = scaled(15.0F);
    const float historyIconSize = scaled(16.0F);
    const float buttonGap = scaled(2.0F);
    const float groupGap = scaled(9.0F);
    const dgui::DguiColor actionIconRest = PackSrgb(154, 158, 157);
    const dgui::DguiColor actionIconActive = PackSrgb(218, 220, 216);
    float leftX = toolbar.x + scaled(8.0F);
    const float buttonY = toolbar.y + (toolbar.height - buttonSize) * 0.5F;
    const std::array fileRoles{
        ui_theme::EditorIconRole::EditorNew,
        ui_theme::EditorIconRole::EditorOpen,
        ui_theme::EditorIconRole::EditorSave,
    };
    constexpr std::array<std::string_view, 3> kFileButtonIds{
        "preview.file.new", "preview.file.open", "preview.file.save"};
    for (std::size_t index = 0; index < fileRoles.size(); ++index) {
        const auto role = fileRoles[index];
        const EditorUiPreviewRect button{leftX, buttonY, buttonSize, buttonSize};
        auto interaction = canvas.HitTarget({.id = {.value = kFileButtonIds[index]},
                                             .rect = ToDguiRect(button),
                                             .disabled = !interactionEnabled});
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        const bool hovered = interaction.Unwrap().hovered;
        const bool pressed = interaction.Unwrap().active;
        auto buttonSurface = DrawCommandButtonSurface(canvas, button, hovered, pressed, palette);
        if (buttonSurface.IsErr()) {
            return buttonSurface;
        }
        const EditorUiPreviewRect icon{
            button.x + (button.width - fileIconSize) * 0.5F,
            button.y + (button.height - fileIconSize) * 0.5F,
            fileIconSize,
            fileIconSize,
        };
        auto drawn =
            DrawAtlasIcon(canvas, context, role, icon, hovered ? actionIconActive : actionIconRest);
        if (drawn.IsErr()) {
            return drawn;
        }
        leftX += buttonSize + buttonGap;
    }

    leftX += groupGap - buttonGap;
    auto fileSeparator =
        DrawToolbarSeparator(canvas, leftX - scaled(4.5F), toolbar, palette.globalToolbar);
    if (fileSeparator.IsErr()) {
        return fileSeparator;
    }
    const std::array historyRoles{
        ui_theme::EditorIconRole::EditorUndo,
        ui_theme::EditorIconRole::EditorRedo,
    };
    constexpr std::array<std::string_view, 2> kHistoryButtonIds{"preview.history.undo",
                                                                "preview.history.redo"};
    for (std::size_t index = 0; index < historyRoles.size(); ++index) {
        const auto role = historyRoles[index];
        const EditorUiPreviewRect button{leftX, buttonY, buttonSize, buttonSize};
        auto interaction = canvas.HitTarget({.id = {.value = kHistoryButtonIds[index]},
                                             .rect = ToDguiRect(button),
                                             .disabled = !interactionEnabled});
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        const bool hovered = interaction.Unwrap().hovered;
        const bool pressed = interaction.Unwrap().active;
        auto buttonSurface = DrawCommandButtonSurface(canvas, button, hovered, pressed, palette);
        if (buttonSurface.IsErr()) {
            return buttonSurface;
        }
        const EditorUiPreviewRect icon{
            button.x + (button.width - historyIconSize) * 0.5F,
            button.y + (button.height - historyIconSize) * 0.5F,
            historyIconSize,
            historyIconSize,
        };
        auto drawn =
            DrawAtlasIcon(canvas, context, role, icon, hovered ? actionIconActive : actionIconRest);
        if (drawn.IsErr()) {
            return drawn;
        }
        leftX += buttonSize + buttonGap;
    }
    const float leftGroupEnd = leftX - buttonGap;
    leftX = leftGroupEnd + groupGap;
    auto shellSeparator = DrawToolbarSeparator(canvas, scaled(kEditorShellPrimaryDividerX), toolbar,
                                               palette.globalToolbar);
    if (shellSeparator.IsErr()) {
        return shellSeparator;
    }

    struct WorkspaceTab {
        std::string_view label;
        ui_theme::EditorIconRole iconRole;
    };
    constexpr std::array workspaceTabs{
        WorkspaceTab{"Scene", ui_theme::EditorIconRole::EditorScene},
        WorkspaceTab{"Materials", ui_theme::EditorIconRole::EditorMaterials},
        WorkspaceTab{"Animation", ui_theme::EditorIconRole::EditorAnimation},
        WorkspaceTab{"Profiler", ui_theme::EditorIconRole::EditorProfiler},
    };
    constexpr std::array<std::string_view, 4> kWorkspaceTabIds{
        "preview.workspace.scene", "preview.workspace.materials", "preview.workspace.animation",
        "preview.workspace.profiler"};
    const float tabGap = scaled(4.0F);
    const float workspaceTabWidth = scaled(108.0F);
    const float workspaceTabRounding = scaled(1.5F);

    float tabX = scaled(kEditorShellPrimaryContentX);
    const float tabY = toolbar.y + scaled(3.0F);
    const float tabHeight = scaled(28.0F);
    for (std::size_t index = 0; index < workspaceTabs.size(); ++index) {
        const auto& tab = workspaceTabs[index];
        const EditorUiPreviewRect tabRect{tabX, tabY, workspaceTabWidth, tabHeight};
        auto interaction = canvas.HitTarget({.id = {.value = kWorkspaceTabIds[index]},
                                             .rect = ToDguiRect(tabRect),
                                             .disabled = !interactionEnabled});
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        const bool hovered = interaction.Unwrap().hovered;
        if (interaction.Unwrap().pressed) {
            state.activeWorkspacePage = static_cast<EditorUiPreviewWorkspacePage>(index);
        }

        const bool active = index == static_cast<std::size_t>(state.activeWorkspacePage);
        const bool pressed = interaction.Unwrap().active;
        const float pressedOffset = pressed ? scaled(1.0F) : 0.0F;
        const auto surfaceState = pressed ? preview_detail::RaisedSurfaceState::Pressed
                                          : (hovered ? preview_detail::RaisedSurfaceState::Hovered
                                                     : preview_detail::RaisedSurfaceState::Rest);
        auto raised = preview_detail::DrawRaisedSurface(
            canvas, preview_detail::RaisedSurfaceDesc{
                        .min = ToMin(tabRect),
                        .max = ToMax(tabRect),
                        .baseColor = active ? PackSrgb(35, 25, 18) : PackSrgb(42, 42, 41),
                        .tintColor = active ? PackSrgb(244, 112, 24, 14) : 0,
                        .rounding = workspaceTabRounding,
                        .state = surfaceState,
                    });
        if (raised.IsErr()) {
            return raised;
        }
        const dgui::DguiColor tabText =
            active ? palette.accent : (hovered ? palette.text : palette.secondary);
        const float workspaceIconSize = scaled(21.0F);
        const float workspaceIconGap = scaled(6.0F);
        constexpr float kWorkspaceFontSize = kFontChromeLabel;
        auto textSize = MeasureText(canvas, typography, tab.label, kWorkspaceFontSize, uiScale);
        if (textSize.IsErr()) {
            return Result<void>::Err(std::move(textSize).TakeError());
        }
        const float contentWidth = workspaceIconSize + workspaceIconGap + textSize.Unwrap().x;
        const float contentX = tabRect.x + (tabRect.width - contentWidth) * 0.5F;
        const EditorUiPreviewRect iconRect{
            contentX,
            tabRect.y + (tabRect.height - workspaceIconSize) * 0.5F + pressedOffset,
            workspaceIconSize,
            workspaceIconSize,
        };
        auto iconDrawn = DrawAtlasIcon(canvas, context, tab.iconRole, iconRect,
                                       (active || hovered) ? kBakedIconActive : kBakedIconRest);
        if (iconDrawn.IsErr()) {
            return iconDrawn;
        }
        auto tabLabel = DrawText(
            canvas, typography,
            {.x = contentX + workspaceIconSize + workspaceIconGap,
             .y = tabRect.y + (tabRect.height - textSize.Unwrap().y) * 0.5F + pressedOffset},
            tab.label, tabText, kWorkspaceFontSize, uiScale);
        if (tabLabel.IsErr()) {
            return tabLabel;
        }
        if (active) {
            const float bottomAccentY = toolbar.y + toolbar.height - scaled(2.0F);
            auto accent = canvas.AddLine({tabRect.x, bottomAccentY},
                                         {tabRect.x + tabRect.width, bottomAccentY}, palette.accent,
                                         scaled(2.0F));
            if (accent.IsErr()) {
                return accent;
            }
        }
        tabX += workspaceTabWidth + tabGap;
    }

    const float debugSeparatorX = tabX + scaled(5.0F);
    auto debugSeparator =
        DrawToolbarSeparator(canvas, debugSeparatorX, toolbar, palette.globalToolbar);
    if (debugSeparator.IsErr()) {
        return debugSeparator;
    }
    constexpr std::array<std::string_view, 3> kDebugConfigurations{"Debug", "Development",
                                                                   "Release"};
    const EditorUiPreviewRect debugRun{debugSeparatorX + scaled(9.0F), toolbar.y + scaled(4.0F),
                                       scaled(28.0F), scaled(28.0F)};
    auto debugRunInteraction = canvas.HitTarget({.id = {.value = "preview.debug.run"},
                                                 .rect = ToDguiRect(debugRun),
                                                 .disabled = !interactionEnabled});
    if (debugRunInteraction.IsErr()) {
        return Result<void>::Err(std::move(debugRunInteraction).TakeError());
    }
    const bool debugRunHovered = debugRunInteraction.Unwrap().hovered;
    const bool debugRunPressed = debugRunInteraction.Unwrap().active;
    const float debugRunPressedOffset = debugRunPressed ? 1.0F : 0.0F;
    if (state.debugSessionActive) {
        auto activeFill = canvas.AddRectFilled(ToMin(debugRun), ToMax(debugRun),
                                               PackSrgb(42, 24, 25), kCommandButtonRounding);
        if (activeFill.IsErr()) {
            return activeFill;
        }
        auto activeBorder = canvas.AddRect(ToMin(debugRun), ToMax(debugRun), PackSrgb(108, 48, 52),
                                           kCommandButtonRounding);
        if (activeBorder.IsErr()) {
            return activeBorder;
        }
    }
    auto debugRunSurface =
        DrawCommandButtonSurface(canvas, debugRun, debugRunHovered, debugRunPressed, palette);
    if (debugRunSurface.IsErr()) {
        return debugRunSurface;
    }
    if (debugRunInteraction.Unwrap().pressed) {
        state.debugSessionActive = !state.debugSessionActive;
    }
    const auto debugRole = state.debugSessionActive ? ui_theme::EditorIconRole::EditorStop
                                                    : ui_theme::EditorIconRole::EditorRun;
    const dgui::DguiColor runTint = state.debugSessionActive ? palette.error : 0xFFFFFFFFU;
    auto debugIcon =
        DrawAtlasIcon(canvas, context, debugRole,
                      {debugRun.x + scaled(4.0F), debugRun.y + scaled(4.0F) + debugRunPressedOffset,
                       scaled(20.0F), scaled(20.0F)},
                      runTint);
    if (debugIcon.IsErr()) {
        return debugIcon;
    }

    const EditorUiPreviewRect debugTarget{debugRun.x + debugRun.width + scaled(4.0F),
                                          toolbar.y + scaled(5.0F), scaled(112.0F), scaled(26.0F)};
    auto debugTargetInteraction = canvas.HitTarget({.id = {.value = "preview.debug.target"},
                                                    .rect = ToDguiRect(debugTarget),
                                                    .disabled = !interactionEnabled});
    if (debugTargetInteraction.IsErr()) {
        return Result<void>::Err(std::move(debugTargetInteraction).TakeError());
    }
    const bool debugHovered = debugTargetInteraction.Unwrap().hovered;
    const bool debugPressed = debugTargetInteraction.Unwrap().active;
    const float debugPressedOffset = debugPressed ? 1.0F : 0.0F;
    auto debugTargetFill =
        canvas.AddRectFilled(ToMin(debugTarget), ToMax(debugTarget), palette.inset, 1.5F);
    if (debugTargetFill.IsErr()) {
        return debugTargetFill;
    }
    auto debugTargetBorder = canvas.AddRect(ToMin(debugTarget), ToMax(debugTarget),
                                            WithAlpha(palette.border, 170), 1.5F);
    if (debugTargetBorder.IsErr()) {
        return debugTargetBorder;
    }
    auto debugTargetSurface =
        DrawCommandButtonSurface(canvas, debugTarget, debugHovered, debugPressed, palette);
    if (debugTargetSurface.IsErr()) {
        return debugTargetSurface;
    }
    if (debugTargetInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "debug-configuration-popup");
        if (opened.IsErr()) {
            return opened;
        }
    }

    auto debugLabel = DrawLabel(canvas, typography,
                                {debugTarget.x + scaled(8.0F), debugTarget.y + debugPressedOffset,
                                 scaled(78.0F), debugTarget.height},
                                kDebugConfigurations[state.selectedDebugConfiguration],
                                palette.text, uiScale, 0.0F, kFontChromeLabel);
    if (debugLabel.IsErr()) {
        return debugLabel;
    }
    auto debugChevron = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                                      {debugTarget.x + debugTarget.width - scaled(18.0F),
                                       debugTarget.y + scaled(7.0F) + debugPressedOffset,
                                       scaled(12.0F), scaled(12.0F)},
                                      palette.secondary);
    if (debugChevron.IsErr()) {
        return debugChevron;
    }
    auto debugPopupPosition = dgui::SetNextWindowPosition(
        context, {debugTarget.x, debugTarget.y + debugTarget.height + 4.0F});
    if (debugPopupPosition.IsErr()) {
        return debugPopupPosition;
    }
    auto debugPopupSize = dgui::SetNextWindowSize(context, {196.0F, 94.0F});
    if (debugPopupSize.IsErr()) {
        return debugPopupSize;
    }
    auto debugPopupStyle =
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::Popup,
                                              .padding = {5.0F, 5.0F},
                                              .firstColor = palette.inset,
                                              .secondColor = palette.border,
                                              .popupRounding = 2.0F});
    if (debugPopupStyle.IsErr()) {
        return Result<void>::Err(std::move(debugPopupStyle).TakeError());
    }
    auto activeDebugPopupStyle = std::move(debugPopupStyle).Unwrap();
    auto debugPopup = dgui::DguiPopupScope::Begin(
        context, {.stableId = "debug-configuration-popup", .noMove = true});
    if (debugPopup.IsErr()) {
        return Result<void>::Err(std::move(debugPopup).TakeError());
    }
    auto activeDebugPopup = std::move(debugPopup).Unwrap();
    if (activeDebugPopup.IsVisible()) {
        const auto popupOrigin = canvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 3> kDebugRowIds{
            "preview.debug.configuration.debug", "preview.debug.configuration.development",
            "preview.debug.configuration.release"};
        for (std::size_t index = 0; index < kDebugConfigurations.size(); ++index) {
            const EditorUiPreviewRect row{
                popupOrigin.x, popupOrigin.y + static_cast<float>(index) * 28.0F, 184.0F, 27.0F};
            const bool selected = state.selectedDebugConfiguration == index;
            auto rowInteraction = canvas.HitTarget({.id = {.value = kDebugRowIds[index]},
                                                    .rect = ToDguiRect(row),
                                                    .disabled = !interactionEnabled});
            if (rowInteraction.IsErr()) {
                return Result<void>::Err(std::move(rowInteraction).TakeError());
            }
            const bool hovered = rowInteraction.Unwrap().hovered;
            if (selected) {
                auto selectedFill =
                    canvas.AddRectFilled(ToMin(row), ToMax(row), palette.surfaceSelected, 1.5F);
                if (selectedFill.IsErr()) {
                    return selectedFill;
                }
                auto selectedAccent = canvas.AddRectFilled(
                    ToMin(row), {row.x + 2.0F, row.y + row.height}, palette.accent, 2.0F);
                if (selectedAccent.IsErr()) {
                    return selectedAccent;
                }
            } else if (hovered) {
                auto hoverFill =
                    canvas.AddRectFilled(ToMin(row), ToMax(row), palette.raisedHover, 1.5F);
                if (hoverFill.IsErr()) {
                    return hoverFill;
                }
            }
            if (rowInteraction.Unwrap().pressed) {
                state.selectedDebugConfiguration = index;
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return closed;
                }
            }
            auto rowLabel =
                DrawLabel(canvas, typography, row, kDebugConfigurations[index],
                          selected ? palette.accent : (hovered ? palette.text : palette.secondary),
                          uiScale, 12.0F, kFontChromeAnnotation);
            if (rowLabel.IsErr()) {
                return rowLabel;
            }
        }
        auto popupEnd = activeDebugPopup.End();
        if (popupEnd.IsErr()) {
            return popupEnd;
        }
    }
    auto debugPopupStyleEnd = activeDebugPopupStyle.End();
    if (debugPopupStyleEnd.IsErr()) {
        return debugPopupStyleEnd;
    }

    if (state.debugSessionActive) {
        const float statusX = debugTarget.x + debugTarget.width + 12.0F;
        auto statusDot = canvas.AddCircleFilled({statusX + 3.0F, toolbar.y + toolbar.height * 0.5F},
                                                3.0F, palette.success);
        if (statusDot.IsErr()) {
            return statusDot;
        }
        auto statusLabel = DrawLabel(
            canvas, typography, {statusX + scaled(11.0F), toolbar.y, scaled(84.0F), toolbar.height},
            "RUNNING", palette.success, uiScale, 0.0F, kFontChromeAnnotation);
        if (statusLabel.IsErr()) {
            return statusLabel;
        }
    }

    const EditorUiPreviewRect settingsButton{toolbar.x + toolbar.width - scaled(36.0F),
                                             toolbar.y + scaled(4.0F), scaled(28.0F),
                                             scaled(28.0F)};
    auto settingsInteraction = canvas.HitTarget({.id = {.value = "preview.settings"},
                                                 .rect = ToDguiRect(settingsButton),
                                                 .disabled = !interactionEnabled});
    if (settingsInteraction.IsErr()) {
        return Result<void>::Err(std::move(settingsInteraction).TakeError());
    }
    const bool settingsHovered = settingsInteraction.Unwrap().hovered;
    const bool settingsPressed = settingsInteraction.Unwrap().active;
    const float settingsPressedOffset = settingsPressed ? 1.0F : 0.0F;
    auto settingsSurface =
        DrawCommandButtonSurface(canvas, settingsButton, settingsHovered, settingsPressed, palette);
    if (settingsSurface.IsErr()) {
        return settingsSurface;
    }
    if (settingsInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "editor-scale-popup");
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto settingsIcon = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorSettings,
                                      {settingsButton.x + scaled(4.0F),
                                       settingsButton.y + scaled(4.0F) + settingsPressedOffset,
                                       scaled(20.0F), scaled(20.0F)},
                                      settingsHovered ? palette.text : palette.secondary);
    if (settingsIcon.IsErr()) {
        return settingsIcon;
    }
    constexpr std::array<std::string_view, 4> kScaleLabels{
        "UI Scale  Auto",
        "UI Scale  100%",
        "UI Scale  125%",
        "UI Scale  150%",
    };
    auto scalePopupPosition = dgui::SetNextWindowPosition(
        context, {settingsButton.x + settingsButton.width - scaled(196.0F),
                  settingsButton.y + settingsButton.height + scaled(4.0F)});
    if (scalePopupPosition.IsErr()) {
        return scalePopupPosition;
    }
    auto scalePopupSize = dgui::SetNextWindowSize(context, {scaled(196.0F), scaled(122.0F)});
    if (scalePopupSize.IsErr()) {
        return scalePopupSize;
    }
    auto scalePopupStyle =
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::Popup,
                                              .padding = {scaled(5.0F), scaled(5.0F)},
                                              .firstColor = palette.inset,
                                              .secondColor = palette.border,
                                              .popupRounding = scaled(2.0F)});
    if (scalePopupStyle.IsErr()) {
        return Result<void>::Err(std::move(scalePopupStyle).TakeError());
    }
    auto activeScalePopupStyle = std::move(scalePopupStyle).Unwrap();
    auto scalePopup =
        dgui::DguiPopupScope::Begin(context, {.stableId = "editor-scale-popup", .noMove = true});
    if (scalePopup.IsErr()) {
        return Result<void>::Err(std::move(scalePopup).TakeError());
    }
    auto activeScalePopup = std::move(scalePopup).Unwrap();
    if (activeScalePopup.IsVisible()) {
        const auto popupOrigin = canvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 4> kScaleRowIds{
            "preview.scale.auto", "preview.scale.100", "preview.scale.125", "preview.scale.150"};
        for (std::size_t index = 0; index < kScaleLabels.size(); ++index) {
            const EditorUiPreviewRect row{popupOrigin.x,
                                          popupOrigin.y + static_cast<float>(index) * scaled(28.0F),
                                          scaled(184.0F), scaled(27.0F)};
            const auto candidate = static_cast<EditorUiPreviewScaleMode>(index);
            const bool selected = scaleMode == candidate;
            auto rowInteraction = canvas.HitTarget({.id = {.value = kScaleRowIds[index]},
                                                    .rect = ToDguiRect(row),
                                                    .disabled = !interactionEnabled});
            if (rowInteraction.IsErr()) {
                return Result<void>::Err(std::move(rowInteraction).TakeError());
            }
            const bool hovered = rowInteraction.Unwrap().hovered;
            if (selected) {
                auto selectedFill = canvas.AddRectFilled(ToMin(row), ToMax(row),
                                                         palette.surfaceSelected, scaled(1.5F));
                if (selectedFill.IsErr()) {
                    return selectedFill;
                }
                auto selectedAccent =
                    canvas.AddRectFilled(ToMin(row), {row.x + scaled(2.0F), row.y + row.height},
                                         palette.accent, scaled(2.0F));
                if (selectedAccent.IsErr()) {
                    return selectedAccent;
                }
            } else if (hovered) {
                auto hoverFill =
                    canvas.AddRectFilled(ToMin(row), ToMax(row), palette.raisedHover, scaled(1.5F));
                if (hoverFill.IsErr()) {
                    return hoverFill;
                }
            }
            if (rowInteraction.Unwrap().pressed) {
                scaleMode = candidate;
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return closed;
                }
            }
            auto rowLabel =
                DrawLabel(canvas, typography, row, kScaleLabels[index],
                          selected ? palette.accent : (hovered ? palette.text : palette.secondary),
                          uiScale, 12.0F, kFontChromeAnnotation);
            if (rowLabel.IsErr()) {
                return rowLabel;
            }
        }
        auto popupEnd = activeScalePopup.End();
        if (popupEnd.IsErr()) {
            return popupEnd;
        }
    }
    auto scalePopupStyleEnd = activeScalePopupStyle.End();
    if (scalePopupStyleEnd.IsErr()) {
        return scalePopupStyleEnd;
    }
    return Result<void>::Ok();
}

struct PreviewChromeInteractions {
    dgui::DguiHitTargetResult project{};
    dgui::DguiHitTargetResult minimize{};
    dgui::DguiHitTargetResult maximize{};
    dgui::DguiHitTargetResult close{};
};

[[nodiscard]] auto ResolveChromeInteractions(dgui::DguiCanvas& canvas,
                                             const PreviewChromeGeometry& chrome,
                                             bool interactionEnabled)
    -> Result<PreviewChromeInteractions> {
    PreviewChromeInteractions interactions{};
    struct Target {
        std::string_view id;
        const EditorUiPreviewRect* rect = nullptr;
        dgui::DguiHitTargetResult* output = nullptr;
    };
    const std::array targets{
        Target{"preview.chrome.project", &chrome.project, &interactions.project},
        Target{"preview.chrome.minimize", &chrome.minimize, &interactions.minimize},
        Target{"preview.chrome.maximize", &chrome.maximize, &interactions.maximize},
        Target{"preview.chrome.close", &chrome.close, &interactions.close},
    };
    for (const auto& target : targets) {
        auto interaction = canvas.HitTarget({.id = {.value = target.id},
                                             .rect = ToDguiRect(*target.rect),
                                             .disabled = !interactionEnabled});
        if (interaction.IsErr()) {
            return Result<PreviewChromeInteractions>::Err(std::move(interaction).TakeError());
        }
        *target.output = interaction.Unwrap();
    }
    return Result<PreviewChromeInteractions>::Ok(interactions);
}

[[nodiscard]] auto DrawChromeAssets(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                                    const PreviewChromeGeometry& chrome,
                                    const PreviewChromeInteractions& interactions,
                                    const PreviewChromePalette& palette, bool maximized,
                                    float uiScale) -> Result<void> {
    const auto& context = frame.Context();

    if (interactions.minimize.hovered) {
        auto hover = canvas.AddRectFilled(ToMin(chrome.minimize), ToMax(chrome.minimize),
                                          palette.controlHover);
        if (hover.IsErr()) {
            return hover;
        }
    }
    if (interactions.maximize.hovered) {
        auto hover = canvas.AddRectFilled(ToMin(chrome.maximize), ToMax(chrome.maximize),
                                          palette.controlHover);
        if (hover.IsErr()) {
            return hover;
        }
    }
    if (interactions.close.hovered) {
        auto hover =
            canvas.AddRectFilled(ToMin(chrome.close), ToMax(chrome.close), palette.dangerHover);
        if (hover.IsErr()) {
            return hover;
        }
    }

    const dgui::DguiColor minimizeTint =
        interactions.minimize.hovered ? palette.text : palette.secondary;
    const dgui::DguiColor maximizeTint =
        interactions.maximize.hovered ? palette.text : palette.secondary;
    const dgui::DguiColor closeTint = interactions.close.hovered ? palette.text : palette.secondary;

    const std::array brandIcons{
        std::pair{
            ui_theme::EditorIconRole::DuctLogo,
            EditorUiPreviewRect{7.0F * uiScale, 10.0F * uiScale, 24.0F * uiScale, 24.0F * uiScale}},
        std::pair{ui_theme::EditorIconRole::DuctEditorWordmark,
                  EditorUiPreviewRect{38.0F * uiScale, 13.0F * uiScale, 120.0F * uiScale,
                                      18.0F * uiScale}},
    };
    for (const auto& [role, rect] : brandIcons) {
        auto drawn = DrawAtlasIcon(canvas, context, role, rect, 0xFFFFFFFFU);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    const float separatorX = std::floor(chrome.brand.x + chrome.brand.width);
    for (const auto& band : preview_detail::BuildRecessedDivider(
             preview_detail::DividerOrientation::Vertical, separatorX, chrome.brand.y,
             chrome.brand.y + chrome.brand.height, palette.background)) {
        auto drawn =
            canvas.AddRectFilled({band.minX, band.minY}, {band.maxX, band.maxY}, band.color);
        if (drawn.IsErr()) {
            return drawn;
        }
    }

    const bool projectHovered = interactions.project.hovered;
    const dgui::DguiColor projectIconTint = WithAlpha(
        projectHovered ? palette.accentHovered : palette.accent, projectHovered ? 240 : 205);
    auto projectIcon =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorProject,
                      {chrome.project.x + 9.0F * uiScale, chrome.project.y + 8.0F * uiScale,
                       16.0F * uiScale, 16.0F * uiScale},
                      projectIconTint);
    if (projectIcon.IsErr()) {
        return projectIcon;
    }
    auto projectChevron =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                      {chrome.project.x + chrome.project.width - 20.0F * uiScale,
                       chrome.project.y + 10.0F * uiScale, 12.0F * uiScale, 12.0F * uiScale},
                      projectHovered ? palette.text : palette.secondary);
    if (projectChevron.IsErr()) {
        return projectChevron;
    }

    const auto centeredIconRect = [uiScale](const EditorUiPreviewRect& button) {
        const float iconSize = 20.0F * uiScale;
        return EditorUiPreviewRect{
            .x = button.x + (button.width - iconSize) * 0.5F,
            .y = button.y + (button.height - iconSize) * 0.5F,
            .width = iconSize,
            .height = iconSize,
        };
    };
    auto minimize = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::ChromeMinimize,
                                  centeredIconRect(chrome.minimize), minimizeTint);
    if (minimize.IsErr()) {
        return minimize;
    }
    auto maximize = DrawAtlasIcon(canvas, context,
                                  maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                            : ui_theme::EditorIconRole::ChromeMaximize,
                                  centeredIconRect(chrome.maximize), maximizeTint);
    if (maximize.IsErr()) {
        return maximize;
    }
    return DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::ChromeClose,
                         centeredIconRect(chrome.close), closeTint);
}

} // namespace

auto DrawEditorUiPreviewSurface(app::EngineContext& engine,
                                EditorChromeController& chromeController,
                                dgui::DguiFrame& dguiFrame, EditorUiPreviewScaleMode& scaleMode,
                                float effectiveDpiScale, bool interactionEnabled,
                                EditorUiPreviewSession& session) -> Result<void> {
    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor UI preview requires a window",
                                 ErrorSubsystem::Editor);
    }

    auto logicalSize = engine.window->GetLogicalSize();
    if (logicalSize.IsErr()) {
        return duct::PropagateError(std::move(logicalSize).TakeError(),
                                    "Editor UI preview logical window size");
    }
    const float windowWidth = static_cast<float>(logicalSize.Unwrap().first);
    const float windowHeight = static_cast<float>(logicalSize.Unwrap().second);
    auto systemScale = engine.window->GetDisplayScale();
    if (systemScale.IsErr()) {
        return duct::PropagateError(std::move(systemScale).TakeError(),
                                    "Editor UI preview system scale");
    }
    if (!std::isfinite(effectiveDpiScale) || effectiveDpiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview effective scale must be positive",
                                 ErrorSubsystem::Editor);
    }
    const float uiScale = effectiveDpiScale / systemScale.Unwrap();
    auto scaledMetrics = ScaleEditorUiPreviewMetrics(EditorUiPreviewMetrics{}, uiScale);
    if (scaledMetrics.IsErr()) {
        return Result<void>::Err(std::move(scaledMetrics).TakeError());
    }
    auto layoutResult =
        BuildEditorUiPreviewLayout(windowWidth, windowHeight, scaledMetrics.Unwrap());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = std::move(layoutResult).Unwrap();
    auto workspaceLayoutResult =
        BuildEditorUiPreviewLayout(windowWidth / uiScale, windowHeight / uiScale);
    if (workspaceLayoutResult.IsErr()) {
        return Result<void>::Err(std::move(workspaceLayoutResult).TakeError());
    }
    const auto workspaceLayout = std::move(workspaceLayoutResult).Unwrap();
    const auto chromeGeometry = BuildChromeGeometry(windowWidth, uiScale);
    auto hitTest =
        SubmitChromeHitTest(*engine.window, chromeController, windowWidth, chromeGeometry);
    if (hitTest.IsErr()) {
        return hitTest;
    }

    auto windowResult = dgui::DguiWindowScope::Begin(
        dguiFrame, {.stableId = "duct.editor.ui_preview",
                    .title = "Editor UI Preview",
                    .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
                    .overlayHeight = windowHeight,
                    .noSavedState = true,
                    .noBackground = true,
                    .noTitleBar = true,
                    .noCollapse = true,
                    .noResize = true,
                    .noMove = true,
                    .noBringToFront = true,
                    .noNavigation = true,
                    .noScrollbar = true,
                    .noScrollWithMouse = true,
                    .noWindowBorder = true});
    if (windowResult.IsErr()) {
        return Result<void>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();
    if (!window.IsVisible()) {
        return window.End();
    }

    auto canvasResult = dgui::DguiCanvas::Create(dguiFrame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto chromeInteractions = ResolveChromeInteractions(canvas, chromeGeometry, interactionEnabled);
    if (chromeInteractions.IsErr()) {
        return Result<void>::Err(std::move(chromeInteractions).TakeError());
    }
    const auto interactions = chromeInteractions.Unwrap();

    auto chromePaletteResult = ResolvePreviewChromePalette(dguiFrame);
    if (chromePaletteResult.IsErr()) {
        return Result<void>::Err(std::move(chromePaletteResult).TakeError());
    }
    const auto chromePalette = chromePaletteResult.Unwrap();
    auto typographyResult = ResolveEditorUiPreviewTypography(dguiFrame.Context());
    if (typographyResult.IsErr()) {
        return Result<void>::Err(std::move(typographyResult).TakeError());
    }
    const auto typography = typographyResult.Unwrap();
    auto background =
        canvas.AddRectFilled({0.0F, 0.0F}, {windowWidth, windowHeight}, chromePalette.background);
    if (background.IsErr()) {
        return background;
    }
    auto titleBar = FillChromeRegion(canvas, layout.titleBar, chromePalette.background);
    if (titleBar.IsErr()) {
        return titleBar;
    }

    const bool projectHovered = interactions.project.hovered;
    auto projectFill = canvas.AddRectFilled(
        ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
        projectHovered ? chromePalette.controlHover : chromePalette.control, 1.5F);
    if (projectFill.IsErr()) {
        return projectFill;
    }
    auto projectBorder =
        canvas.AddRect(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                       WithAlpha(chromePalette.border, 170), 1.5F);
    if (projectBorder.IsErr()) {
        return projectBorder;
    }
    auto menuLabel =
        DrawLabel(canvas, typography, chromeGeometry.menus,
                  "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
                  chromePalette.secondary, uiScale,
                  kEditorShellPrimaryContentX * uiScale - chromeGeometry.menus.x);
    if (menuLabel.IsErr()) {
        return menuLabel;
    }
    auto documentLabel = DrawCenteredLabel(canvas, typography, chromeGeometry.document,
                                           "foundry_blockout.ductscene  *", chromePalette.secondary,
                                           uiScale, kFontChromeTitle);
    if (documentLabel.IsErr()) {
        return documentLabel;
    }
    auto projectLabel = DrawLabel(canvas, typography, chromeGeometry.project, "Foundry Prototype",
                                  chromePalette.text, uiScale, 31.0F, 12.0F);
    if (projectLabel.IsErr()) {
        return projectLabel;
    }

    auto globalToolbar =
        DrawGlobalToolbar(dguiFrame, canvas, layout.globalToolbar, chromePalette, typography,
                          session.surface, scaleMode, uiScale, interactionEnabled);
    if (globalToolbar.IsErr()) {
        return globalToolbar;
    }
    auto workspace = DrawEditorUiPreviewWorkspace(dguiFrame, workspaceLayout,
                                                  session.surface.activeWorkspacePage, uiScale,
                                                  interactionEnabled, session.workspace);
    if (workspace.IsErr()) {
        return workspace;
    }
    auto maximizedResult = engine.window->IsMaximized();
    if (maximizedResult.IsErr()) {
        return Result<void>::Err(std::move(maximizedResult).TakeError());
    }
    auto chromeAssets = DrawChromeAssets(dguiFrame, canvas, chromeGeometry, interactions,
                                         chromePalette, maximizedResult.Unwrap(), uiScale);
    if (chromeAssets.IsErr()) {
        return chromeAssets;
    }

    const bool maximized = maximizedResult.Unwrap();
    const float outlineRounding = maximized ? 0.0F : 8.0F;
    auto outerOutline = canvas.AddRect({0.5F, 0.5F}, {windowWidth - 0.5F, windowHeight - 0.5F},
                                       WithAlpha(chromePalette.border, 180), outlineRounding, 0.5F);
    if (outerOutline.IsErr()) {
        return outerOutline;
    }
    auto innerOutline =
        canvas.AddRect({1.5F, 1.5F}, {windowWidth - 1.5F, windowHeight - 1.5F},
                       WithAlpha(chromePalette.border, 48),
                       maximized ? 0.0F : std::max(0.0F, outlineRounding - 1.0F), 0.5F);
    if (innerOutline.IsErr()) {
        return innerOutline;
    }

    Result<void> chromeAction = Result<void>::Ok();
    if (interactions.minimize.pressed) {
        chromeAction = chromeController.Minimize(*engine.window);
    }
    if (chromeAction.IsOk() && interactions.maximize.pressed) {
        auto capabilities = engine.window->GetChromeCapabilities();
        if (capabilities.IsErr()) {
            chromeAction = Result<void>::Err(std::move(capabilities).TakeError());
        } else if (capabilities.Unwrap().maximizeButtonActionOwner ==
                   platform::WindowMaximizeButtonActionOwner::Client) {
            chromeAction = chromeController.MaximizeOrRestore(*engine.window);
        }
    }
    if (chromeAction.IsOk() && interactions.close.pressed) {
        chromeAction = chromeController.RequestClose(*engine.window);
    }
    auto windowEnd = window.End();
    if (windowEnd.IsErr()) {
        return windowEnd;
    }
    return chromeAction;
}

} // namespace duct::editor
