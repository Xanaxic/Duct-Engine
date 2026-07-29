#include "editor_ui_preview_surface.h"

#include "editor_ui_preview_divider.h"
#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_relief.h"
#include "editor_ui_preview_scale.h"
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

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct PreviewChromePalette {
    math::float4 shadowLinear{};
    ImU32 background = 0;
    ImU32 globalToolbar = 0;
    ImU32 toolbar = 0;
    ImU32 raisedHover = 0;
    ImU32 inset = 0;
    ImU32 border = 0;
    ImU32 borderStrong = 0;
    ImU32 shadow = 0;
    ImU32 text = 0;
    ImU32 secondary = 0;
    ImU32 accent = 0;
    ImU32 accentHovered = 0;
    ImU32 surfaceSelected = 0;
    ImU32 control = 0;
    ImU32 controlHover = 0;
    ImU32 dangerHover = 0;
    ImU32 success = 0;
    ImU32 error = 0;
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

[[nodiscard]] auto Contains(const EditorUiPreviewRect& rect, const ImVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.y >= rect.y && point.x < rect.x + rect.width &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto ToMin(const EditorUiPreviewRect& rect) noexcept -> ImVec2 {
    return {rect.x, rect.y};
}

[[nodiscard]] auto ToMax(const EditorUiPreviewRect& rect) noexcept -> ImVec2 {
    return {rect.x + rect.width, rect.y + rect.height};
}

[[nodiscard]] auto WithAlpha(ImU32 color, std::uint8_t alpha) noexcept -> ImU32 {
    return (color & 0x00FFFFFFU) | (static_cast<ImU32>(alpha) << 24U);
}

[[nodiscard]] auto PackSrgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                            std::uint8_t alpha = 255) noexcept -> ImU32 {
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

void FillChromeRegion(ImDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 fill,
                      math::float4 shadowLinear) {
    drawList.AddRectFilled(ToMin(rect), ToMax(rect), fill);
    constexpr float kShadowHeight = 3.0F;
    const ImVec2 shadowMin{rect.x, rect.y + rect.height - kShadowHeight};
    const ImVec2 shadowMax{rect.x + rect.width, rect.y + rect.height};
    auto shadowTop = shadowLinear;
    shadowTop.w = 0.0F;
    auto shadowBottom = shadowLinear;
    shadowBottom.w = 72.0F / 255.0F;
    drawList.AddRectFilledMultiColor(shadowMin, shadowMax, dgui::PackColor(shadowTop),
                                     dgui::PackColor(shadowTop), dgui::PackColor(shadowBottom),
                                     dgui::PackColor(shadowBottom));
}

// Text sizes must come from this set only: the ImGui backend uses the legacy static
// font atlas (imgui_font_atlas.cpp does not advertise
// ImGuiBackendFlags_RendererHasTextures) and uploads it once at init, so an unbaked
// size rasterises glyphs that never reach the GPU. Each value has a matching entry in
// imgui_font_assets.cpp.
constexpr float kFontChromeTitle = 13.0F;
constexpr float kFontChromeLabel = 12.0F;
constexpr float kFontChromeAnnotation = 11.0F;

[[nodiscard]] auto SnapTextPosition(ImVec2 position) noexcept -> ImVec2 {
    const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
    if (std::isfinite(framebufferScale.x) && framebufferScale.x > 0.0F) {
        position.x = std::round(position.x * framebufferScale.x) / framebufferScale.x;
    }
    if (std::isfinite(framebufferScale.y) && framebufferScale.y > 0.0F) {
        position.y = std::round(position.y * framebufferScale.y) / framebufferScale.y;
    }
    return position;
}

[[nodiscard]] auto MeasureText(const EditorUiPreviewTypography& typography, std::string_view text,
                               float fontSize, float uiScale) -> ImVec2 {
    ImFont* font = typography.FontForLogicalSize(fontSize);
    IM_ASSERT(font != nullptr);
    return font->CalcTextSizeA(fontSize * uiScale, 10000.0F, 0.0F, text.data(),
                               text.data() + text.size());
}

void DrawText(ImDrawList& drawList, const EditorUiPreviewTypography& typography, ImVec2 position,
              std::string_view text, ImU32 color, float fontSize, float uiScale) {
    ImFont* font = typography.FontForLogicalSize(fontSize);
    IM_ASSERT(font != nullptr);
    drawList.AddText(font, fontSize * uiScale, SnapTextPosition(position), color, text.data(),
                     text.data() + text.size());
}

void DrawLabel(ImDrawList& drawList, const EditorUiPreviewTypography& typography,
               const EditorUiPreviewRect& rect, std::string_view text, ImU32 color, float uiScale,
               float leftInset = 10.0F, float fontSize = kFontChromeLabel) {
    const ImVec2 textSize = MeasureText(typography, text, fontSize, uiScale);
    DrawText(drawList, typography,
             {rect.x + leftInset * uiScale, rect.y + (rect.height - textSize.y) * 0.5F}, text,
             color, fontSize, uiScale);
}

void DrawCenteredLabel(ImDrawList& drawList, const EditorUiPreviewTypography& typography,
                       const EditorUiPreviewRect& rect, std::string_view text, ImU32 color,
                       float uiScale, float fontSize = kFontChromeLabel) {
    const ImVec2 size = MeasureText(typography, text, fontSize, uiScale);
    DrawText(drawList, typography,
             {rect.x + (rect.width - size.x) * 0.5F, rect.y + (rect.height - size.y) * 0.5F}, text,
             color, fontSize, uiScale);
}

[[nodiscard]] auto InvisibleRectButton(const char* id, const EditorUiPreviewRect& rect) -> bool {
    ImGui::SetCursorScreenPos(ToMin(rect));
    return ImGui::InvisibleButton(id, {rect.width, rect.height});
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
    auto assign = [&](ImU32& target, ui_theme::UiColorRole role) -> Result<void> {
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
    // Preview-only PM/AI tonal profile. PackSrgb keeps the authored sRGB value on the
    // renderer's linear-color path.
    palette.globalToolbar = PackSrgb(28, 28, 28);

    auto shadowLinear = ui_theme::TryColor(*ui->theme, ui_theme::UiColorRole::NavigationShadow);
    if (shadowLinear.IsErr()) {
        return Result<PreviewChromePalette>::Err(std::move(shadowLinear).TakeError());
    }
    palette.shadowLinear = shadowLinear.Unwrap();

    return Result<PreviewChromePalette>::Ok(palette);
}

[[nodiscard]] auto DrawAtlasIcon(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                 ui_theme::EditorIconRole role, const EditorUiPreviewRect& rect,
                                 ImU32 tint) -> Result<void> {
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

void DrawToolbarSeparator(ImDrawList& drawList, float x, const EditorUiPreviewRect& toolbar,
                          ImU32 baseColor) {
    preview_detail::DrawRecessedDivider(drawList, preview_detail::DividerOrientation::Vertical, x,
                                        toolbar.y + 8.0F, toolbar.y + toolbar.height - 8.0F,
                                        baseColor);
}

// Baked graphite icons carry their own shading and cannot be recoloured, so an
// icon reads its interactive state as a brightness lift rather than a hue shift.
// Keep their tints on the same authored-sRGB -> linear runtime path as the PM.
const ImU32 kBakedIconRest = PackSrgb(206, 206, 202);
const ImU32 kBakedIconActive = PackSrgb(242, 242, 238);

constexpr float kCommandButtonRounding = 1.5F;

void DrawCommandButtonSurface(ImDrawList& drawList, const EditorUiPreviewRect& button, bool hovered,
                              bool pressed, const PreviewChromePalette& palette) {
    const ImVec2 min = ToMin(button);
    const ImVec2 max = ToMax(button);
    if (pressed) {
        drawList.AddRectFilled(min, max, palette.inset, kCommandButtonRounding);
        drawList.AddLine({button.x + 2.0F, button.y + 1.0F},
                         {button.x + button.width - 2.0F, button.y + 1.0F},
                         WithAlpha(palette.shadow, 210), 1.0F);
        drawList.AddLine({button.x + 2.0F, button.y + button.height - 1.5F},
                         {button.x + button.width - 2.0F, button.y + button.height - 1.5F},
                         WithAlpha(palette.borderStrong, 38), 1.0F);
        drawList.AddRect(min, max, WithAlpha(palette.border, 170), kCommandButtonRounding);
        return;
    }
    if (hovered) {
        drawList.AddRectFilled(min, max, palette.raisedHover, kCommandButtonRounding);
        drawList.AddLine({button.x + 2.0F, button.y + 1.5F},
                         {button.x + button.width - 2.0F, button.y + 1.5F},
                         WithAlpha(palette.borderStrong, 36), 1.0F);
        drawList.AddRect(min, max, WithAlpha(palette.border, 150), kCommandButtonRounding);
    }
}

[[nodiscard]] auto
DrawGlobalToolbar(dgui::DguiFrame& frame, ImDrawList& drawList, const EditorUiPreviewRect& toolbar,
                  const PreviewChromePalette& palette, const EditorUiPreviewTypography& typography,
                  EditorUiPreviewWorkspacePage& activeWorkspacePage,
                  EditorUiPreviewScaleMode& scaleMode, float uiScale) -> Result<void> {
    static const auto kGlobalToolbarTone = preview_detail::MakeExactSrgbSurfaceTone(29, 29, 28);
    preview_detail::DrawExactSrgbSurface(drawList, ToMin(toolbar), ToMax(toolbar),
                                         kGlobalToolbarTone);
    auto canvasResult = dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto& context = frame.Context();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    const auto scaled = [uiScale](float value) noexcept { return value * uiScale; };
    const float buttonSize = scaled(28.0F);
    const float fileIconSize = scaled(15.0F);
    const float historyIconSize = scaled(16.0F);
    const float buttonGap = scaled(2.0F);
    const float groupGap = scaled(9.0F);
    const ImU32 actionIconRest = PackSrgb(154, 158, 157);
    const ImU32 actionIconActive = PackSrgb(218, 220, 216);
    float leftX = toolbar.x + scaled(8.0F);
    const float buttonY = toolbar.y + (toolbar.height - buttonSize) * 0.5F;
    const std::array fileRoles{
        ui_theme::EditorIconRole::EditorNew,
        ui_theme::EditorIconRole::EditorOpen,
        ui_theme::EditorIconRole::EditorSave,
    };
    for (const auto role : fileRoles) {
        const EditorUiPreviewRect button{leftX, buttonY, buttonSize, buttonSize};
        const bool hovered = Contains(button, mouse);
        const bool pressed = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        DrawCommandButtonSurface(drawList, button, hovered, pressed, palette);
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
    DrawToolbarSeparator(drawList, leftX - scaled(4.5F), toolbar, palette.globalToolbar);
    const std::array historyRoles{
        ui_theme::EditorIconRole::EditorUndo,
        ui_theme::EditorIconRole::EditorRedo,
    };
    for (const auto role : historyRoles) {
        const EditorUiPreviewRect button{leftX, buttonY, buttonSize, buttonSize};
        const bool hovered = Contains(button, mouse);
        const bool pressed = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        DrawCommandButtonSurface(drawList, button, hovered, pressed, palette);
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
    DrawToolbarSeparator(drawList, scaled(kEditorShellPrimaryDividerX), toolbar,
                         palette.globalToolbar);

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
    const float tabGap = scaled(4.0F);
    const float workspaceTabWidth = scaled(108.0F);
    const float workspaceTabRounding = scaled(1.5F);

    float tabX = scaled(kEditorShellPrimaryContentX);
    const float tabY = toolbar.y + scaled(4.0F);
    const float tabHeight = scaled(25.0F);
    for (std::size_t index = 0; index < workspaceTabs.size(); ++index) {
        const auto& tab = workspaceTabs[index];
        const EditorUiPreviewRect tabRect{tabX, tabY, workspaceTabWidth, tabHeight};
        const bool hovered = Contains(tabRect, mouse);
        ImGui::PushID(static_cast<int>(index));
        if (InvisibleRectButton("workspace-tab", tabRect)) {
            activeWorkspacePage = static_cast<EditorUiPreviewWorkspacePage>(index);
        }
        ImGui::PopID();

        const bool active = index == static_cast<std::size_t>(activeWorkspacePage);
        const bool pressed = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const float pressedOffset = pressed ? scaled(1.0F) : 0.0F;
        const auto surfaceState = pressed ? preview_detail::RaisedSurfaceState::Pressed
                                          : (hovered ? preview_detail::RaisedSurfaceState::Hovered
                                                     : preview_detail::RaisedSurfaceState::Rest);
        preview_detail::DrawRaisedSurface(
            drawList, preview_detail::RaisedSurfaceDesc{
                          .min = ToMin(tabRect),
                          .max = ToMax(tabRect),
                          .baseColor = active ? PackSrgb(28, 18, 12) : palette.globalToolbar,
                          .tintColor = active ? PackSrgb(244, 112, 24, 14) : 0,
                          .rounding = workspaceTabRounding,
                          .state = surfaceState,
                      });
        const ImU32 tabText =
            active ? palette.accent : (hovered ? palette.text : palette.secondary);
        const float workspaceIconSize = scaled(20.0F);
        const float workspaceIconGap = scaled(6.0F);
        constexpr float kWorkspaceFontSize = kFontChromeLabel;
        const ImVec2 textSize = MeasureText(typography, tab.label, kWorkspaceFontSize, uiScale);
        const float contentWidth = workspaceIconSize + workspaceIconGap + textSize.x;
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
        DrawText(drawList, typography,
                 {contentX + workspaceIconSize + workspaceIconGap,
                  tabRect.y + (tabRect.height - textSize.y) * 0.5F + pressedOffset},
                 tab.label, tabText, kWorkspaceFontSize, uiScale);
        if (active) {
            drawList.AddLine({tabRect.x, toolbar.y + 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + 0.5F}, palette.accent, 1.0F);
            drawList.AddLine({tabRect.x, toolbar.y + toolbar.height - 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + toolbar.height - 0.5F},
                             palette.accent, 2.0F);
        }
        tabX += workspaceTabWidth + tabGap;
    }

    const float debugSeparatorX = tabX + scaled(5.0F);
    DrawToolbarSeparator(drawList, debugSeparatorX, toolbar, palette.globalToolbar);
    static std::size_t selectedDebugConfiguration = 0;
    static bool debugSessionActive = false;
    constexpr std::array<std::string_view, 3> kDebugConfigurations{"Debug", "Development",
                                                                   "Release"};
    const EditorUiPreviewRect debugRun{debugSeparatorX + scaled(9.0F), toolbar.y + scaled(4.0F),
                                       scaled(28.0F), scaled(28.0F)};
    const bool debugRunHovered = Contains(debugRun, mouse);
    const bool debugRunPressed = debugRunHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float debugRunPressedOffset = debugRunPressed ? 1.0F : 0.0F;
    if (debugSessionActive) {
        drawList.AddRectFilled(ToMin(debugRun), ToMax(debugRun), PackSrgb(42, 24, 25),
                               kCommandButtonRounding);
        drawList.AddRect(ToMin(debugRun), ToMax(debugRun), PackSrgb(108, 48, 52),
                         kCommandButtonRounding);
    }
    DrawCommandButtonSurface(drawList, debugRun, debugRunHovered, debugRunPressed, palette);
    ImGui::PushID("debug-run-button");
    const bool debugRunClicked = InvisibleRectButton("debug-run-button", debugRun);
    ImGui::PopID();
    if (debugRunClicked) {
        debugSessionActive = !debugSessionActive;
    }
    const auto debugRole = debugSessionActive ? ui_theme::EditorIconRole::EditorStop
                                              : ui_theme::EditorIconRole::EditorRun;
    const ImU32 runTint = debugSessionActive ? palette.error : 0xFFFFFFFFU;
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
    const bool debugHovered = Contains(debugTarget, mouse);
    const bool debugPressed = debugHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float debugPressedOffset = debugPressed ? 1.0F : 0.0F;
    drawList.AddRectFilled(ToMin(debugTarget), ToMax(debugTarget), palette.inset, 1.5F);
    drawList.AddRect(ToMin(debugTarget), ToMax(debugTarget), WithAlpha(palette.border, 170), 1.5F);
    DrawCommandButtonSurface(drawList, debugTarget, debugHovered, debugPressed, palette);
    ImGui::PushID("debug-target-selector");
    const bool debugTargetPressed = InvisibleRectButton("debug-target-selector", debugTarget);
    ImGui::PopID();
    if (debugTargetPressed) {
        ImGui::OpenPopup("debug-configuration-popup");
    }

    DrawLabel(drawList, typography,
              {debugTarget.x + scaled(8.0F), debugTarget.y + debugPressedOffset, scaled(78.0F),
               debugTarget.height},
              kDebugConfigurations[selectedDebugConfiguration], palette.text, uiScale, 0.0F,
              kFontChromeLabel);
    auto debugChevron = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                                      {debugTarget.x + debugTarget.width - scaled(18.0F),
                                       debugTarget.y + scaled(7.0F) + debugPressedOffset,
                                       scaled(12.0F), scaled(12.0F)},
                                      palette.secondary);
    if (debugChevron.IsErr()) {
        return debugChevron;
    }
    ImGui::SetNextWindowPos({debugTarget.x, debugTarget.y + debugTarget.height + 4.0F},
                            ImGuiCond_Appearing);
    ImGui::SetNextWindowSize({196.0F, 94.0F}, ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {5.0F, 5.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 2.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0F);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, palette.inset);
    ImGui::PushStyleColor(ImGuiCol_Border, palette.border);
    if (ImGui::BeginPopup("debug-configuration-popup", ImGuiWindowFlags_NoMove |
                                                           ImGuiWindowFlags_NoSavedSettings |
                                                           ImGuiWindowFlags_NoTitleBar)) {
        ImDrawList& popupDrawList = *ImGui::GetWindowDrawList();
        const ImVec2 popupOrigin = ImGui::GetCursorScreenPos();
        for (std::size_t index = 0; index < kDebugConfigurations.size(); ++index) {
            const EditorUiPreviewRect row{
                popupOrigin.x, popupOrigin.y + static_cast<float>(index) * 28.0F, 184.0F, 27.0F};
            const bool selected = selectedDebugConfiguration == index;
            const bool hovered = Contains(row, ImGui::GetIO().MousePos);
            if (selected) {
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), palette.surfaceSelected, 1.5F);
                popupDrawList.AddRectFilled(ToMin(row), {row.x + 2.0F, row.y + row.height},
                                            palette.accent, 2.0F);
            } else if (hovered) {
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), palette.raisedHover, 1.5F);
            }
            ImGui::PushID(static_cast<int>(index));
            if (InvisibleRectButton("debug-configuration-row", row)) {
                selectedDebugConfiguration = index;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
            DrawLabel(popupDrawList, typography, row, kDebugConfigurations[index],
                      selected ? palette.accent : (hovered ? palette.text : palette.secondary),
                      uiScale, 12.0F, kFontChromeAnnotation);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);

    if (debugSessionActive) {
        const float statusX = debugTarget.x + debugTarget.width + 12.0F;
        drawList.AddCircleFilled({statusX + 3.0F, toolbar.y + toolbar.height * 0.5F}, 3.0F,
                                 palette.success);
        DrawLabel(drawList, typography,
                  {statusX + scaled(11.0F), toolbar.y, scaled(84.0F), toolbar.height}, "RUNNING",
                  palette.success, uiScale, 0.0F, kFontChromeAnnotation);
    }

    const EditorUiPreviewRect settingsButton{toolbar.x + toolbar.width - scaled(36.0F),
                                             toolbar.y + scaled(4.0F), scaled(28.0F),
                                             scaled(28.0F)};
    const bool settingsHovered = Contains(settingsButton, mouse);
    const bool settingsPressed = settingsHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float settingsPressedOffset = settingsPressed ? 1.0F : 0.0F;
    DrawCommandButtonSurface(drawList, settingsButton, settingsHovered, settingsPressed, palette);
    ImGui::PushID("editor-settings-button");
    const bool settingsClicked = InvisibleRectButton("editor-settings-button", settingsButton);
    ImGui::PopID();
    if (settingsClicked) {
        ImGui::OpenPopup("editor-scale-popup");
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
    ImGui::SetNextWindowPos({settingsButton.x + settingsButton.width - scaled(196.0F),
                             settingsButton.y + settingsButton.height + scaled(4.0F)},
                            ImGuiCond_Appearing);
    ImGui::SetNextWindowSize({scaled(196.0F), scaled(122.0F)}, ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {scaled(5.0F), scaled(5.0F)});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, scaled(2.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0F);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, palette.inset);
    ImGui::PushStyleColor(ImGuiCol_Border, palette.border);
    if (ImGui::BeginPopup("editor-scale-popup", ImGuiWindowFlags_NoMove |
                                                    ImGuiWindowFlags_NoSavedSettings |
                                                    ImGuiWindowFlags_NoTitleBar)) {
        ImDrawList& popupDrawList = *ImGui::GetWindowDrawList();
        const ImVec2 popupOrigin = ImGui::GetCursorScreenPos();
        for (std::size_t index = 0; index < kScaleLabels.size(); ++index) {
            const EditorUiPreviewRect row{popupOrigin.x,
                                          popupOrigin.y + static_cast<float>(index) * scaled(28.0F),
                                          scaled(184.0F), scaled(27.0F)};
            const auto candidate = static_cast<EditorUiPreviewScaleMode>(index);
            const bool selected = scaleMode == candidate;
            const bool hovered = Contains(row, ImGui::GetIO().MousePos);
            if (selected) {
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), palette.surfaceSelected,
                                            scaled(1.5F));
                popupDrawList.AddRectFilled(ToMin(row), {row.x + scaled(2.0F), row.y + row.height},
                                            palette.accent, scaled(2.0F));
            } else if (hovered) {
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), palette.raisedHover,
                                            scaled(1.5F));
            }
            ImGui::PushID(static_cast<int>(index));
            if (InvisibleRectButton("editor-scale-row", row)) {
                scaleMode = candidate;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
            DrawLabel(popupDrawList, typography, row, kScaleLabels[index],
                      selected ? palette.accent : (hovered ? palette.text : palette.secondary),
                      uiScale, 12.0F, kFontChromeAnnotation);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawChromeAssets(dgui::DguiFrame& frame, ImDrawList& drawList,
                                    const PreviewChromeGeometry& chrome,
                                    const PreviewChromePalette& palette, bool maximized,
                                    float uiScale) -> Result<void> {
    auto canvasResult = dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto& context = frame.Context();

    const auto mouse = ImGui::GetIO().MousePos;
    if (Contains(chrome.minimize, mouse)) {
        drawList.AddRectFilled(ToMin(chrome.minimize), ToMax(chrome.minimize),
                               palette.controlHover);
    }
    if (Contains(chrome.maximize, mouse)) {
        drawList.AddRectFilled(ToMin(chrome.maximize), ToMax(chrome.maximize),
                               palette.controlHover);
    }
    if (Contains(chrome.close, mouse)) {
        drawList.AddRectFilled(ToMin(chrome.close), ToMax(chrome.close), palette.dangerHover);
    }

    const ImU32 minimizeTint = Contains(chrome.minimize, mouse) ? palette.text : palette.secondary;
    const ImU32 maximizeTint = Contains(chrome.maximize, mouse) ? palette.text : palette.secondary;
    const ImU32 closeTint = Contains(chrome.close, mouse) ? palette.text : palette.secondary;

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
    preview_detail::DrawRecessedDivider(drawList, preview_detail::DividerOrientation::Vertical,
                                        separatorX, chrome.brand.y,
                                        chrome.brand.y + chrome.brand.height, palette.background);

    const ImU32 projectIconTint =
        Contains(chrome.project, mouse) ? palette.text : palette.secondary;
    auto projectFolder =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorProjectFolder,
                      {chrome.project.x + 10.0F * uiScale, chrome.project.y + 9.0F * uiScale,
                       14.0F * uiScale, 14.0F * uiScale},
                      projectIconTint);
    if (projectFolder.IsErr()) {
        return projectFolder;
    }
    auto projectChevron =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                      {chrome.project.x + chrome.project.width - 20.0F * uiScale,
                       chrome.project.y + 10.0F * uiScale, 12.0F * uiScale, 12.0F * uiScale},
                      projectIconTint);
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
                                float effectiveDpiScale) -> Result<void> {
    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor UI preview requires a window",
                                 ErrorSubsystem::Editor);
    }

    const ImGuiIO& io = ImGui::GetIO();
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
        BuildEditorUiPreviewLayout(io.DisplaySize.x, io.DisplaySize.y, scaledMetrics.Unwrap());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = std::move(layoutResult).Unwrap();
    auto workspaceLayoutResult =
        BuildEditorUiPreviewLayout(io.DisplaySize.x / uiScale, io.DisplaySize.y / uiScale);
    if (workspaceLayoutResult.IsErr()) {
        return Result<void>::Err(std::move(workspaceLayoutResult).TakeError());
    }
    const auto workspaceLayout = std::move(workspaceLayoutResult).Unwrap();
    const auto chromeGeometry = BuildChromeGeometry(io.DisplaySize.x, uiScale);
    auto hitTest =
        SubmitChromeHitTest(*engine.window, chromeController, io.DisplaySize.x, chromeGeometry);
    if (hitTest.IsErr()) {
        return hitTest;
    }

    ImGui::SetNextWindowPos({0.0F, 0.0F});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(0.0F);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    const bool previewVisible =
        ImGui::Begin("Editor UI Preview###duct.editor.ui_preview", nullptr, kFlags);
    ImGui::PopStyleVar();
    if (!previewVisible) {
        ImGui::End();
        return Result<void>::Ok();
    }

    auto chromePaletteResult = ResolvePreviewChromePalette(dguiFrame);
    if (chromePaletteResult.IsErr()) {
        ImGui::End();
        return Result<void>::Err(std::move(chromePaletteResult).TakeError());
    }
    const auto chromePalette = chromePaletteResult.Unwrap();
    auto typographyResult = ResolveEditorUiPreviewTypography(dguiFrame.Context());
    if (typographyResult.IsErr()) {
        ImGui::End();
        return Result<void>::Err(std::move(typographyResult).TakeError());
    }
    const auto typography = typographyResult.Unwrap();
    static EditorUiPreviewWorkspacePage activeWorkspacePage = EditorUiPreviewWorkspacePage::Scene;
    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled({0.0F, 0.0F}, io.DisplaySize, chromePalette.background);
    FillChromeRegion(drawList, layout.titleBar, chromePalette.background,
                     chromePalette.shadowLinear);

    const bool projectHovered = Contains(chromeGeometry.project, ImGui::GetIO().MousePos);
    drawList.AddRectFilled(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                           projectHovered ? chromePalette.controlHover : chromePalette.inset, 1.5F);
    drawList.AddRect(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                     WithAlpha(chromePalette.border, 170), 1.5F);
    DrawLabel(drawList, typography, chromeGeometry.menus,
              "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
              chromePalette.secondary, uiScale,
              kEditorShellPrimaryContentX * uiScale - chromeGeometry.menus.x);
    DrawCenteredLabel(drawList, typography, chromeGeometry.document,
                      "foundry_blockout.ductscene  *", chromePalette.secondary, uiScale,
                      kFontChromeTitle);
    DrawLabel(drawList, typography, chromeGeometry.project, "Foundry Prototype", chromePalette.text,
              uiScale, 31.0F, 12.0F);

    auto globalToolbar = DrawGlobalToolbar(dguiFrame, drawList, layout.globalToolbar, chromePalette,
                                           typography, activeWorkspacePage, scaleMode, uiScale);
    if (globalToolbar.IsErr()) {
        ImGui::End();
        return globalToolbar;
    }
    auto workspace =
        DrawEditorUiPreviewWorkspace(dguiFrame, workspaceLayout, activeWorkspacePage, uiScale);
    if (workspace.IsErr()) {
        ImGui::End();
        return workspace;
    }
    constexpr float kGlobalToolbarShadowHeight = 3.0F;
    auto globalToolbarShadowTop = chromePalette.shadowLinear;
    globalToolbarShadowTop.w = 96.0F / 255.0F;
    auto globalToolbarShadowBottom = chromePalette.shadowLinear;
    globalToolbarShadowBottom.w = 0.0F;
    const float globalToolbarBottom = layout.globalToolbar.y + layout.globalToolbar.height;
    drawList.AddRectFilledMultiColor(
        {layout.globalToolbar.x, globalToolbarBottom},
        {layout.globalToolbar.x + layout.globalToolbar.width,
         globalToolbarBottom + kGlobalToolbarShadowHeight},
        dgui::PackColor(globalToolbarShadowTop), dgui::PackColor(globalToolbarShadowTop),
        dgui::PackColor(globalToolbarShadowBottom), dgui::PackColor(globalToolbarShadowBottom));

    auto maximizedResult = engine.window->IsMaximized();
    if (maximizedResult.IsErr()) {
        ImGui::End();
        return Result<void>::Err(std::move(maximizedResult).TakeError());
    }
    auto chromeAssets = DrawChromeAssets(dguiFrame, drawList, chromeGeometry, chromePalette,
                                         maximizedResult.Unwrap(), uiScale);
    if (chromeAssets.IsErr()) {
        ImGui::End();
        return chromeAssets;
    }

    const bool maximized = maximizedResult.Unwrap();
    const float outlineRounding = maximized ? 0.0F : 8.0F;
    drawList.AddRect({0.5F, 0.5F}, {io.DisplaySize.x - 0.5F, io.DisplaySize.y - 0.5F},
                     WithAlpha(chromePalette.border, 180), outlineRounding, 0, 0.5F);
    drawList.AddRect({1.5F, 1.5F}, {io.DisplaySize.x - 1.5F, io.DisplaySize.y - 1.5F},
                     WithAlpha(chromePalette.border, 48),
                     maximized ? 0.0F : std::max(0.0F, outlineRounding - 1.0F), 0, 0.5F);

    Result<void> chromeAction = Result<void>::Ok();
    if (InvisibleRectButton("##preview-minimize", chromeGeometry.minimize)) {
        chromeAction = chromeController.Minimize(*engine.window);
    }
    if (chromeAction.IsOk() && InvisibleRectButton("##preview-maximize", chromeGeometry.maximize)) {
        auto capabilities = engine.window->GetChromeCapabilities();
        if (capabilities.IsErr()) {
            chromeAction = Result<void>::Err(std::move(capabilities).TakeError());
        } else if (capabilities.Unwrap().maximizeButtonActionOwner ==
                   platform::WindowMaximizeButtonActionOwner::Client) {
            chromeAction = chromeController.MaximizeOrRestore(*engine.window);
        }
    }
    if (chromeAction.IsOk() && InvisibleRectButton("##preview-close", chromeGeometry.close)) {
        chromeAction = chromeController.RequestClose(*engine.window);
    }
    ImGui::End();
    return chromeAction;
}

} // namespace duct::editor
