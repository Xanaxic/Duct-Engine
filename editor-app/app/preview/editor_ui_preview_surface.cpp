#include "editor_ui_preview_surface.h"

#include "editor_ui_preview_layout.h"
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
    math::float4 borderLinear{};
    math::float4 shadowLinear{};
    ImU32 background = 0;
    ImU32 toolbar = 0;
    ImU32 border = 0;
    ImU32 text = 0;
    ImU32 secondary = 0;
    ImU32 accent = 0;
    ImU32 accentHovered = 0;
    ImU32 control = 0;
    ImU32 controlHover = 0;
    ImU32 dangerHover = 0;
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

[[nodiscard]] auto BuildChromeGeometry(float width) noexcept -> PreviewChromeGeometry {
    constexpr float kButtonWidth = 46.0F;
    constexpr float kHeight = 44.0F;
    const float closeX = width - kButtonWidth;
    const float maximizeX = closeX - kButtonWidth;
    const float minimizeX = maximizeX - kButtonWidth;
    constexpr float kProjectWidth = 160.0F;
    const float projectX = minimizeX - kProjectWidth - 8.0F;
    constexpr float kDocumentWidth = 360.0F;
    const float documentX = (width - kDocumentWidth) * 0.5F;
    return {
        .brand = {0.0F, 0.0F, kEditorShellPrimaryDividerX, kHeight},
        .menus = {kEditorShellPrimaryDividerX, 0.0F, 324.0F, kHeight},
        .document = {documentX, 0.0F, kDocumentWidth, kHeight},
        .project = {projectX, 6.0F, kProjectWidth, 32.0F},
        .minimize = {minimizeX, 0.0F, kButtonWidth, kHeight},
        .maximize = {maximizeX, 0.0F, kButtonWidth, kHeight},
        .close = {closeX, 0.0F, kButtonWidth, kHeight},
    };
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, EditorChromeController& chrome,
                                       float logicalWidth, const PreviewChromeGeometry& geometry)
    -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }

    constexpr float kResize = 6.0F;
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = 44;
    provider.fallbackResizeBorder = 6;
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft,
              {0.0F, 0.0F, kResize, kResize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
              {logicalWidth - kResize, 0.0F, kResize, kResize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTop,
              {kResize, 0.0F, logicalWidth - (kResize * 2.0F), kResize});
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddRegion(provider, platform::WindowHitTestRegion::Caption,
              {0.0F, kResize, logicalWidth, 44.0F - kResize});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

void FillChromeRegion(ImDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 fill) {
    drawList.AddRectFilledMultiColor(ToMin(rect), ToMax(rect), PackSrgb(15, 15, 14),
                                     PackSrgb(15, 15, 14), fill, fill);
    constexpr float kShadowHeight = 5.0F;
    const ImVec2 shadowMin{rect.x, rect.y + rect.height - kShadowHeight};
    const ImVec2 shadowMax{rect.x + rect.width, rect.y + rect.height};
    constexpr ImU32 kShadowTop = IM_COL32(0, 0, 0, 0);
    constexpr ImU32 kShadowBottom = IM_COL32(0, 0, 0, 92);
    drawList.AddRectFilledMultiColor(shadowMin, shadowMax, kShadowTop, kShadowTop, kShadowBottom,
                                     kShadowBottom);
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
    const float framebufferScale = ImGui::GetIO().DisplayFramebufferScale.x;
    if (!std::isfinite(framebufferScale) || framebufferScale <= 0.0F) {
        return position;
    }
    return {std::round(position.x * framebufferScale) / framebufferScale,
            std::round(position.y * framebufferScale) / framebufferScale};
}

[[nodiscard]] auto MeasureText(std::string_view text, float fontSize) -> ImVec2 {
    return ImGui::GetFont()->CalcTextSizeA(fontSize, 10000.0F, 0.0F, text.data(),
                                           text.data() + text.size());
}

void DrawText(ImDrawList& drawList, ImVec2 position, std::string_view text, ImU32 color,
              float fontSize) {
    drawList.AddText(ImGui::GetFont(), fontSize, SnapTextPosition(position), color, text.data(),
                     text.data() + text.size());
}

void DrawLabel(ImDrawList& drawList, const EditorUiPreviewRect& rect, std::string_view text,
               ImU32 color, float leftInset = 10.0F,
               float fontSize = kFontChromeLabel) {
    const ImVec2 textSize = MeasureText(text, fontSize);
    DrawText(drawList, {rect.x + leftInset, rect.y + (rect.height - textSize.y) * 0.5F}, text,
             color, fontSize);
}

void DrawCenteredLabel(ImDrawList& drawList, const EditorUiPreviewRect& rect, std::string_view text,
                       ImU32 color, float fontSize = kFontChromeLabel) {
    const ImVec2 size = MeasureText(text, fontSize);
    DrawText(drawList,
             {rect.x + (rect.width - size.x) * 0.5F, rect.y + (rect.height - size.y) * 0.5F}, text,
             color, fontSize);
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
    std::array<Result<void>, 10> colorResults = {
        assign(palette.background, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.accentHovered, ui_theme::UiColorRole::AccentHovered),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<PreviewChromePalette>::Err(std::move(result).TakeError());
        }
    }
    auto borderLinear = ui_theme::TryColor(*ui->theme, ui_theme::UiColorRole::Border);
    if (borderLinear.IsErr()) {
        return Result<PreviewChromePalette>::Err(std::move(borderLinear).TakeError());
    }
    palette.borderLinear = borderLinear.Unwrap();
    auto shadowLinear = ui_theme::TryColor(*ui->theme, ui_theme::UiColorRole::NavigationShadow);
    if (shadowLinear.IsErr()) {
        return Result<PreviewChromePalette>::Err(std::move(shadowLinear).TakeError());
    }
    palette.shadowLinear = shadowLinear.Unwrap();

    // Preview-only art direction. Keep Project Manager's shared token contract and
    // authored-sRGB -> linear runtime conversion intact while testing the Editor chassis.
    palette.background = PackSrgb(9, 9, 8);
    palette.toolbar = PackSrgb(16, 16, 16);
    palette.border = PackSrgb(42, 42, 40);
    palette.text = PackSrgb(209, 209, 205);
    palette.secondary = PackSrgb(148, 148, 144);
    palette.accent = PackSrgb(244, 112, 24);
    palette.accentHovered = PackSrgb(255, 137, 40);
    palette.control = palette.toolbar;
    palette.controlHover = PackSrgb(24, 24, 24);
    palette.dangerHover = PackSrgb(134, 39, 46);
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
                          ImU32 color) {
    const float pixelAlignedX = std::floor(x);
    drawList.AddLine({pixelAlignedX, toolbar.y + 8.0F},
                     {pixelAlignedX, toolbar.y + toolbar.height - 8.0F}, color, 1.0F);
}

// Baked graphite icons carry their own shading and cannot be recoloured, so an
// icon reads its interactive state as a brightness lift rather than a hue shift.
// Keep their tints on the same authored-sRGB -> linear runtime path as the PM.
const ImU32 kBakedIconRest = PackSrgb(206, 206, 202);
const ImU32 kBakedIconActive = PackSrgb(242, 242, 238);

constexpr float kCommandButtonRounding = 1.5F;

// Light falls from the upper-left across the whole bar. A raised key catches it
// on the top lip; a sunken well inverts that, going dark at the top and picking
// up a thin highlight on the lower-right lip where the recess wall faces up.
void DrawCommandButtonSurface(ImDrawList& drawList, const EditorUiPreviewRect& button, bool hovered,
                              bool pressed) {
    const ImVec2 min = ToMin(button);
    const ImVec2 max = ToMax(button);
    if (pressed) {
        drawList.AddRectFilled(min, max, PackSrgb(8, 8, 7), kCommandButtonRounding);
        drawList.AddRectFilled({button.x + 2.0F, button.y + 1.0F},
                               {button.x + button.width - 2.0F, button.y + 3.5F},
                               PackSrgb(3, 3, 3));
        drawList.AddLine({button.x + 2.0F, button.y + button.height - 1.5F},
                         {button.x + button.width - 2.0F, button.y + button.height - 1.5F},
                         PackSrgb(48, 48, 46), 1.0F);
        drawList.AddLine({button.x + button.width - 1.5F, button.y + 4.0F},
                         {button.x + button.width - 1.5F, button.y + button.height - 2.0F},
                         PackSrgb(35, 35, 33), 1.0F);
        drawList.AddRect(min, max, PackSrgb(6, 6, 5), kCommandButtonRounding);
        return;
    }
    if (hovered) {
        drawList.AddRectFilled(min, max, PackSrgb(29, 29, 27), kCommandButtonRounding);
        drawList.AddLine({button.x + 2.0F, button.y + 1.5F},
                         {button.x + button.width - 2.0F, button.y + 1.5F}, PackSrgb(55, 55, 52),
                         1.0F);
        drawList.AddRect(min, max, PackSrgb(44, 44, 41), kCommandButtonRounding);
    }
}

[[nodiscard]] auto DrawGlobalToolbar(dgui::DguiFrame& frame, ImDrawList& drawList,
                                     const EditorUiPreviewRect& toolbar,
                                     const PreviewChromePalette& palette,
                                     EditorUiPreviewWorkspacePage& activeWorkspacePage)
    -> Result<void> {
    drawList.AddRectFilled(ToMin(toolbar), ToMax(toolbar), palette.toolbar);
    constexpr float kChromeShadowHeight = 4.0F;
    constexpr ImU32 kChromeShadowTop = IM_COL32(0, 0, 0, 112);
    constexpr ImU32 kChromeShadowBottom = IM_COL32(0, 0, 0, 0);
    drawList.AddRectFilledMultiColor(
        {toolbar.x, toolbar.y}, {toolbar.x + toolbar.width, toolbar.y + kChromeShadowHeight},
        kChromeShadowTop, kChromeShadowTop, kChromeShadowBottom, kChromeShadowBottom);
    auto canvasResult = dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto& context = frame.Context();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    constexpr float kButtonSize = 28.0F;
    constexpr float kIconSize = 20.0F;
    constexpr float kButtonGap = 2.0F;
    constexpr float kGroupGap = 9.0F;
    auto separatorLinear = palette.borderLinear;
    separatorLinear.w = 180.0F / 255.0F;
    const ImU32 separatorColor = dgui::PackColor(separatorLinear);
    float leftX = toolbar.x + 8.0F;
    const float buttonY = toolbar.y + (toolbar.height - kButtonSize) * 0.5F;
    const std::array fileRoles{
        ui_theme::EditorIconRole::EditorNew,
        ui_theme::EditorIconRole::EditorOpen,
        ui_theme::EditorIconRole::EditorSave,
    };
    for (const auto role : fileRoles) {
        const EditorUiPreviewRect button{leftX, buttonY, kButtonSize, kButtonSize};
        const bool hovered = Contains(button, mouse);
        const bool pressed = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        DrawCommandButtonSurface(drawList, button, hovered, pressed);
        const EditorUiPreviewRect icon{
            button.x + (button.width - kIconSize) * 0.5F,
            button.y + (button.height - kIconSize) * 0.5F,
            kIconSize,
            kIconSize,
        };
        auto drawn =
            DrawAtlasIcon(canvas, context, role, icon, hovered ? kBakedIconActive : kBakedIconRest);
        if (drawn.IsErr()) {
            return drawn;
        }
        leftX += kButtonSize + kButtonGap;
    }

    leftX += kGroupGap - kButtonGap;
    DrawToolbarSeparator(drawList, leftX - 4.5F, toolbar, separatorColor);
    const std::array historyRoles{
        ui_theme::EditorIconRole::EditorUndo,
        ui_theme::EditorIconRole::EditorRedo,
    };
    for (const auto role : historyRoles) {
        const EditorUiPreviewRect button{leftX, buttonY, kButtonSize, kButtonSize};
        const bool hovered = Contains(button, mouse);
        const bool pressed = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        DrawCommandButtonSurface(drawList, button, hovered, pressed);
        const EditorUiPreviewRect icon{
            button.x + (button.width - kIconSize) * 0.5F,
            button.y + (button.height - kIconSize) * 0.5F,
            kIconSize,
            kIconSize,
        };
        auto drawn =
            DrawAtlasIcon(canvas, context, role, icon, hovered ? kBakedIconActive : kBakedIconRest);
        if (drawn.IsErr()) {
            return drawn;
        }
        leftX += kButtonSize + kButtonGap;
    }
    const float leftGroupEnd = leftX - kButtonGap;
    leftX = leftGroupEnd + kGroupGap;
    DrawToolbarSeparator(drawList, kEditorShellPrimaryDividerX, toolbar, separatorColor);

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
    constexpr float kTabGap = 4.0F;
    constexpr float kWorkspaceTabWidth = 108.0F;
    constexpr float kWorkspaceTabRounding = 1.5F;

    float tabX = kEditorShellPrimaryContentX;
    const float tabY = toolbar.y + 4.0F;
    constexpr float kTabHeight = 25.0F;
    for (std::size_t index = 0; index < workspaceTabs.size(); ++index) {
        const auto& tab = workspaceTabs[index];
        const EditorUiPreviewRect tabRect{tabX, tabY, kWorkspaceTabWidth, kTabHeight};
        const bool hovered = Contains(tabRect, mouse);
        ImGui::PushID(static_cast<int>(index));
        if (InvisibleRectButton("workspace-tab", tabRect)) {
            activeWorkspacePage = static_cast<EditorUiPreviewWorkspacePage>(index);
        }
        ImGui::PopID();

        const bool active = index == static_cast<std::size_t>(activeWorkspacePage);
        const ImU32 tabFill =
            active ? PackSrgb(28, 18, 12) : (hovered ? PackSrgb(28, 28, 26) : PackSrgb(14, 14, 13));
        drawList.AddRectFilled(ToMin(tabRect), ToMax(tabRect), tabFill, kWorkspaceTabRounding);
        if (active) {
            drawList.AddRectFilled(ToMin(tabRect), ToMax(tabRect), PackSrgb(244, 112, 24, 14),
                                   kWorkspaceTabRounding);
        } else {
            drawList.AddRect(ToMin(tabRect), ToMax(tabRect),
                             hovered ? PackSrgb(52, 52, 49) : PackSrgb(33, 33, 31),
                             kWorkspaceTabRounding);
        }
        const ImU32 tabText =
            active ? palette.accent : (hovered ? palette.text : palette.secondary);
        constexpr float kWorkspaceIconSize = 20.0F;
        constexpr float kWorkspaceIconGap = 6.0F;
        constexpr float kWorkspaceFontSize = kFontChromeLabel;
        const ImVec2 textSize = MeasureText(tab.label, kWorkspaceFontSize);
        const float contentWidth = kWorkspaceIconSize + kWorkspaceIconGap + textSize.x;
        const float contentX = tabRect.x + (tabRect.width - contentWidth) * 0.5F;
        const EditorUiPreviewRect iconRect{
            contentX,
            tabRect.y + (tabRect.height - kWorkspaceIconSize) * 0.5F,
            kWorkspaceIconSize,
            kWorkspaceIconSize,
        };
        auto iconDrawn = DrawAtlasIcon(canvas, context, tab.iconRole, iconRect,
                                       (active || hovered) ? kBakedIconActive : kBakedIconRest);
        if (iconDrawn.IsErr()) {
            return iconDrawn;
        }
        DrawText(drawList,
                 {contentX + kWorkspaceIconSize + kWorkspaceIconGap,
                  tabRect.y + (tabRect.height - textSize.y) * 0.5F},
                 tab.label, tabText, kWorkspaceFontSize);
        if (active) {
            drawList.AddLine({tabRect.x, toolbar.y + 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + 0.5F}, palette.accent, 1.0F);
            drawList.AddLine({tabRect.x, toolbar.y + toolbar.height - 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + toolbar.height - 0.5F},
                             palette.accent, 2.0F);
        } else if (hovered) {
            const ImU32 hoverTabLine = PackSrgb(80, 80, 76);
            drawList.AddLine({tabRect.x, toolbar.y + 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + 0.5F}, hoverTabLine, 1.0F);
            drawList.AddLine({tabRect.x, toolbar.y + toolbar.height - 0.5F},
                             {tabRect.x + tabRect.width, toolbar.y + toolbar.height - 0.5F},
                             hoverTabLine, 1.0F);
        }
        tabX += kWorkspaceTabWidth + kTabGap;
    }

    const float debugSeparatorX = tabX + 5.0F;
    DrawToolbarSeparator(drawList, debugSeparatorX, toolbar, separatorColor);
    static std::size_t selectedDebugConfiguration = 0;
    static bool debugSessionActive = false;
    constexpr std::array<std::string_view, 3> kDebugConfigurations{"Debug", "Development",
                                                                   "Release"};
    const EditorUiPreviewRect debugRun{debugSeparatorX + 9.0F, toolbar.y + 4.0F, 28.0F, 28.0F};
    const bool debugRunHovered = Contains(debugRun, mouse);
    const bool debugRunPressed = debugRunHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float debugRunPressedOffset = debugRunPressed ? 1.0F : 0.0F;
    if (debugSessionActive) {
        drawList.AddRectFilled(ToMin(debugRun), ToMax(debugRun), PackSrgb(42, 24, 25),
                               kCommandButtonRounding);
        drawList.AddRect(ToMin(debugRun), ToMax(debugRun), PackSrgb(108, 48, 52),
                         kCommandButtonRounding);
    }
    DrawCommandButtonSurface(drawList, debugRun, debugRunHovered, debugRunPressed);
    ImGui::PushID("debug-run-button");
    const bool debugRunClicked = InvisibleRectButton("debug-run-button", debugRun);
    ImGui::PopID();
    if (debugRunClicked) {
        debugSessionActive = !debugSessionActive;
    }
    const auto debugRole = debugSessionActive ? ui_theme::EditorIconRole::EditorStop
                                              : ui_theme::EditorIconRole::EditorRun;
    const ImU32 runTint = debugSessionActive ? PackSrgb(232, 91, 98) : 0xFFFFFFFFU;
    auto debugIcon = DrawAtlasIcon(
        canvas, context, debugRole,
        {debugRun.x + 4.0F, debugRun.y + 4.0F + debugRunPressedOffset, 20.0F, 20.0F}, runTint);
    if (debugIcon.IsErr()) {
        return debugIcon;
    }

    const EditorUiPreviewRect debugTarget{debugRun.x + debugRun.width + 4.0F, toolbar.y + 5.0F,
                                          112.0F, 26.0F};
    const bool debugHovered = Contains(debugTarget, mouse);
    const bool debugPressed = debugHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float debugPressedOffset = debugPressed ? 1.0F : 0.0F;
    drawList.AddRectFilled(ToMin(debugTarget), ToMax(debugTarget), PackSrgb(15, 15, 14), 1.5F);
    drawList.AddRect(ToMin(debugTarget), ToMax(debugTarget), PackSrgb(41, 41, 38), 1.5F);
    DrawCommandButtonSurface(drawList, debugTarget, debugHovered, debugPressed);
    ImGui::PushID("debug-target-selector");
    const bool debugTargetPressed = InvisibleRectButton("debug-target-selector", debugTarget);
    ImGui::PopID();
    if (debugTargetPressed) {
        ImGui::OpenPopup("debug-configuration-popup");
    }

    DrawLabel(drawList,
              {debugTarget.x + 8.0F, debugTarget.y + debugPressedOffset, 78.0F, debugTarget.height},
              kDebugConfigurations[selectedDebugConfiguration], palette.text, 0.0F,
              kFontChromeLabel);
    auto debugChevron = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                                      {debugTarget.x + debugTarget.width - 18.0F,
                                       debugTarget.y + 7.0F + debugPressedOffset, 12.0F, 12.0F},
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
    ImGui::PushStyleColor(ImGuiCol_PopupBg, PackSrgb(14, 14, 13));
    ImGui::PushStyleColor(ImGuiCol_Border, PackSrgb(46, 46, 43));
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
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), PackSrgb(29, 19, 12), 1.5F);
                popupDrawList.AddRectFilled(ToMin(row), {row.x + 2.0F, row.y + row.height},
                                            palette.accent, 2.0F);
            } else if (hovered) {
                popupDrawList.AddRectFilled(ToMin(row), ToMax(row), PackSrgb(28, 28, 26), 1.5F);
            }
            ImGui::PushID(static_cast<int>(index));
            if (InvisibleRectButton("debug-configuration-row", row)) {
                selectedDebugConfiguration = index;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
            DrawLabel(popupDrawList, row, kDebugConfigurations[index],
                      selected ? palette.accent : (hovered ? palette.text : palette.secondary),
                      12.0F, kFontChromeAnnotation);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);

    if (debugSessionActive) {
        const float statusX = debugTarget.x + debugTarget.width + 12.0F;
        drawList.AddCircleFilled({statusX + 3.0F, toolbar.y + toolbar.height * 0.5F}, 3.0F,
                                 PackSrgb(83, 214, 119));
        DrawLabel(drawList, {statusX + 11.0F, toolbar.y, 84.0F, toolbar.height}, "RUNNING",
                  PackSrgb(122, 216, 146), 0.0F, kFontChromeAnnotation);
    }

    const EditorUiPreviewRect settingsButton{toolbar.x + toolbar.width - 36.0F, toolbar.y + 4.0F,
                                             28.0F, 28.0F};
    const bool settingsHovered = Contains(settingsButton, mouse);
    const bool settingsPressed = settingsHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float settingsPressedOffset = settingsPressed ? 1.0F : 0.0F;
    DrawCommandButtonSurface(drawList, settingsButton, settingsHovered, settingsPressed);
    ImGui::PushID("editor-settings-button");
    [[maybe_unused]] const bool settingsClicked =
        InvisibleRectButton("editor-settings-button", settingsButton);
    ImGui::PopID();
    auto settingsIcon = DrawAtlasIcon(
        canvas, context, ui_theme::EditorIconRole::EditorSettings,
        {settingsButton.x + 4.0F, settingsButton.y + 4.0F + settingsPressedOffset, 20.0F, 20.0F},
        settingsHovered ? palette.text : palette.secondary);
    if (settingsIcon.IsErr()) {
        return settingsIcon;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawChromeAssets(dgui::DguiFrame& frame, ImDrawList& drawList,
                                    const PreviewChromeGeometry& chrome,
                                    const PreviewChromePalette& palette, bool maximized)
    -> Result<void> {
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
        std::pair{ui_theme::EditorIconRole::DuctLogo,
                  EditorUiPreviewRect{7.0F, 10.0F, 24.0F, 24.0F}},
        std::pair{ui_theme::EditorIconRole::DuctEditorWordmark,
                  EditorUiPreviewRect{38.0F, 13.0F, 120.0F, 18.0F}},
    };
    for (const auto& [role, rect] : brandIcons) {
        auto drawn = DrawAtlasIcon(canvas, context, role, rect, 0xFFFFFFFFU);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    const float separatorX = std::floor(chrome.brand.x + chrome.brand.width);
    auto brandSeparatorLinear = palette.borderLinear;
    brandSeparatorLinear.w = 180.0F / 255.0F;
    drawList.AddLine({separatorX, chrome.brand.y},
                     {separatorX, chrome.brand.y + chrome.brand.height - 1.0F},
                     dgui::PackColor(brandSeparatorLinear), 1.0F);

    const ImU32 projectIconTint =
        Contains(chrome.project, mouse) ? palette.text : palette.secondary;
    auto projectFolder = DrawAtlasIcon(
        canvas, context, ui_theme::EditorIconRole::EditorProjectFolder,
        {chrome.project.x + 10.0F, chrome.project.y + 9.0F, 14.0F, 14.0F}, projectIconTint);
    if (projectFolder.IsErr()) {
        return projectFolder;
    }
    auto projectChevron = DrawAtlasIcon(
        canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
        {chrome.project.x + chrome.project.width - 20.0F, chrome.project.y + 10.0F, 12.0F, 12.0F},
        projectIconTint);
    if (projectChevron.IsErr()) {
        return projectChevron;
    }

    const auto centeredIconRect = [](const EditorUiPreviewRect& button) {
        return EditorUiPreviewRect{
            .x = button.x + (button.width - 20.0F) * 0.5F,
            .y = button.y + (button.height - 20.0F) * 0.5F,
            .width = 20.0F,
            .height = 20.0F,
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
                                dgui::DguiFrame& dguiFrame) -> Result<void> {
    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor UI preview requires a window",
                                 ErrorSubsystem::Editor);
    }

    const ImGuiIO& io = ImGui::GetIO();
    auto layoutResult = BuildEditorUiPreviewLayout(io.DisplaySize.x, io.DisplaySize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = std::move(layoutResult).Unwrap();
    const auto chromeGeometry = BuildChromeGeometry(io.DisplaySize.x);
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
    static EditorUiPreviewWorkspacePage activeWorkspacePage = EditorUiPreviewWorkspacePage::Scene;
    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled({0.0F, 0.0F}, io.DisplaySize, PackSrgb(5, 5, 4));
    FillChromeRegion(drawList, layout.titleBar, chromePalette.background);

    const bool projectHovered = Contains(chromeGeometry.project, ImGui::GetIO().MousePos);
    drawList.AddRectFilled(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                           projectHovered ? chromePalette.controlHover : chromePalette.control,
                           1.5F);
    drawList.AddRect(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                     chromePalette.border, 1.5F);
    DrawLabel(drawList, chromeGeometry.menus,
              "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
              chromePalette.secondary,
              kEditorShellPrimaryContentX - chromeGeometry.menus.x);
    DrawCenteredLabel(drawList, chromeGeometry.document, "foundry_blockout.ductscene  *",
                      chromePalette.secondary, kFontChromeTitle);
    DrawLabel(drawList, chromeGeometry.project, "Foundry Prototype", chromePalette.text, 31.0F,
              12.0F);

    auto globalToolbar = DrawGlobalToolbar(dguiFrame, drawList, layout.globalToolbar, chromePalette,
                                           activeWorkspacePage);
    if (globalToolbar.IsErr()) {
        ImGui::End();
        return globalToolbar;
    }
    auto workspace = DrawEditorUiPreviewWorkspace(dguiFrame, layout, activeWorkspacePage);
    if (workspace.IsErr()) {
        ImGui::End();
        return workspace;
    }
    constexpr float kGlobalToolbarShadowHeight = 8.0F;
    auto globalToolbarShadowTop = chromePalette.shadowLinear;
    globalToolbarShadowTop.w = 224.0F / 255.0F;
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
                                         maximizedResult.Unwrap());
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
