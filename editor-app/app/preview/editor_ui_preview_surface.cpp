#include "editor_ui_preview_surface.h"

#include "editor_ui_preview_layout.h"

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

struct PreviewPalette {
    ImU32 canvas = IM_COL32(14, 15, 17, 255);
    ImU32 chrome = IM_COL32(20, 21, 23, 255);
    ImU32 toolbar = IM_COL32(25, 26, 29, 255);
    ImU32 panel = IM_COL32(22, 23, 26, 255);
    ImU32 panelRaised = IM_COL32(27, 28, 31, 255);
    ImU32 viewport = IM_COL32(17, 18, 20, 255);
    ImU32 border = IM_COL32(54, 56, 61, 255);
    ImU32 borderStrong = IM_COL32(72, 74, 80, 255);
    ImU32 text = IM_COL32(211, 213, 217, 255);
    ImU32 textMuted = IM_COL32(133, 137, 145, 255);
    ImU32 close = IM_COL32(178, 58, 58, 255);
};

struct PreviewChromePalette {
    ImU32 background = 0;
    ImU32 toolbar = 0;
    ImU32 border = 0;
    ImU32 text = 0;
    ImU32 secondary = 0;
    ImU32 accent = 0;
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
        .brand = {0.0F, 0.0F, 166.0F, kHeight},
        .menus = {166.0F, 0.0F, 324.0F, kHeight},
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

void FillRegion(ImDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 fill, ImU32 border) {
    drawList.AddRectFilled(ToMin(rect), ToMax(rect), fill);
    drawList.AddRect(ToMin(rect), ToMax(rect), border);
}

void FillChromeRegion(ImDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 fill) {
    drawList.AddRectFilled(ToMin(rect), ToMax(rect), fill);
    constexpr float kShadowHeight = 3.0F;
    const ImVec2 shadowMin{rect.x, rect.y + rect.height - kShadowHeight};
    const ImVec2 shadowMax{rect.x + rect.width, rect.y + rect.height};
    constexpr ImU32 kShadowTop = IM_COL32(0, 0, 0, 0);
    constexpr ImU32 kShadowBottom = IM_COL32(0, 0, 0, 48);
    drawList.AddRectFilledMultiColor(shadowMin, shadowMax, kShadowTop, kShadowTop, kShadowBottom,
                                     kShadowBottom);
}

[[nodiscard]] auto MeasureText(std::string_view text, float fontSize) -> ImVec2 {
    return ImGui::GetFont()->CalcTextSizeA(fontSize, 10000.0F, 0.0F, text.data(),
                                           text.data() + text.size());
}

void DrawLabel(ImDrawList& drawList, const EditorUiPreviewRect& rect, std::string_view text,
               ImU32 color, float leftInset = 10.0F, float fontSize = 15.5F) {
    const ImVec2 textSize = MeasureText(text, fontSize);
    drawList.AddText(ImGui::GetFont(), fontSize,
                     {rect.x + leftInset, rect.y + (rect.height - textSize.y) * 0.5F}, color,
                     text.data(), text.data() + text.size());
}

void DrawCenteredLabel(ImDrawList& drawList, const EditorUiPreviewRect& rect, std::string_view text,
                       ImU32 color, float fontSize = 15.5F) {
    const ImVec2 size = MeasureText(text, fontSize);
    drawList.AddText(
        ImGui::GetFont(), fontSize,
        {rect.x + (rect.width - size.x) * 0.5F, rect.y + (rect.height - size.y) * 0.5F}, color,
        text.data(), text.data() + text.size());
}

void DrawToolRailLabel(ImDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 color) {
    constexpr std::string_view kLabel = "TOOLS";
    constexpr float kFontSize = 10.0F;
    constexpr float kLineHeight = 12.0F;
    const float startY = rect.y + (rect.height - (kLineHeight * kLabel.size())) * 0.5F;
    for (std::size_t index = 0; index < kLabel.size(); ++index) {
        const char* begin = kLabel.data() + index;
        const char* end = begin + 1;
        const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(kFontSize, 10000.0F, 0.0F, begin, end);
        drawList.AddText(ImGui::GetFont(), kFontSize,
                         {rect.x + (rect.width - size.x) * 0.5F,
                          startY + (kLineHeight * static_cast<float>(index))},
                         color, begin, end);
    }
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
    std::array<Result<void>, 9> colorResults = {
        assign(palette.background, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<PreviewChromePalette>::Err(std::move(result).TakeError());
        }
    }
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
    const float pixelAlignedX = std::floor(x) + 0.5F;
    drawList.AddLine({pixelAlignedX, toolbar.y + 8.0F},
                     {pixelAlignedX, toolbar.y + toolbar.height - 8.0F}, color, 0.5F);
}

void DrawToolbarTextButton(ImDrawList& drawList, const EditorUiPreviewRect& rect,
                           std::string_view label, const PreviewChromePalette& palette,
                           bool emphasized = false) {
    const bool hovered = Contains(rect, ImGui::GetIO().MousePos);
    if (hovered || emphasized) {
        drawList.AddRectFilled(ToMin(rect), ToMax(rect),
                               hovered ? palette.controlHover : palette.control, 3.0F);
        drawList.AddRect(ToMin(rect), ToMax(rect), WithAlpha(palette.border, 120), 3.0F);
    }
    DrawCenteredLabel(drawList, rect, label, hovered ? palette.text : palette.secondary, 12.0F);
}

[[nodiscard]] auto DrawGlobalToolbar(dgui::DguiFrame& frame, ImDrawList& drawList,
                                     const EditorUiPreviewRect& toolbar,
                                     const PreviewChromePalette& palette) -> Result<void> {
    drawList.AddRectFilled(ToMin(toolbar), ToMax(toolbar), palette.toolbar);
    constexpr float kChromeShadowHeight = 4.0F;
    constexpr ImU32 kChromeShadowTop = IM_COL32(0, 0, 0, 112);
    constexpr ImU32 kChromeShadowBottom = IM_COL32(0, 0, 0, 0);
    drawList.AddRectFilledMultiColor(
        {toolbar.x, toolbar.y}, {toolbar.x + toolbar.width, toolbar.y + kChromeShadowHeight},
        kChromeShadowTop, kChromeShadowTop, kChromeShadowBottom, kChromeShadowBottom);
    drawList.AddLine({toolbar.x, toolbar.y + toolbar.height - 0.5F},
                     {toolbar.x + toolbar.width, toolbar.y + toolbar.height - 0.5F},
                     WithAlpha(palette.border, 180), 1.0F);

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
    const ImU32 separatorColor = WithAlpha(palette.border, 180);
    float leftX = toolbar.x + 8.0F;
    const float buttonY = toolbar.y + (toolbar.height - kButtonSize) * 0.5F;
    const std::array fileRoles{
        ui_theme::EditorIconRole::EditorNew,
        ui_theme::EditorIconRole::EditorOpen,
        ui_theme::EditorIconRole::EditorSave,
    };
    for (const auto role : fileRoles) {
        const EditorUiPreviewRect button{leftX, buttonY, kButtonSize, kButtonSize};
        if (Contains(button, mouse)) {
            drawList.AddRectFilled(ToMin(button), ToMax(button), palette.controlHover, 3.0F);
        }
        const EditorUiPreviewRect icon{
            button.x + (button.width - kIconSize) * 0.5F,
            button.y + (button.height - kIconSize) * 0.5F,
            kIconSize,
            kIconSize,
        };
        auto drawn = DrawAtlasIcon(canvas, context, role, icon, 0xFFFFFFFFU);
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
        if (Contains(button, mouse)) {
            drawList.AddRectFilled(ToMin(button), ToMax(button), palette.controlHover, 3.0F);
        }
        const EditorUiPreviewRect icon{
            button.x + (button.width - kIconSize) * 0.5F,
            button.y + (button.height - kIconSize) * 0.5F,
            kIconSize,
            kIconSize,
        };
        auto drawn = DrawAtlasIcon(canvas, context, role, icon, 0xFFFFFFFFU);
        if (drawn.IsErr()) {
            return drawn;
        }
        leftX += kButtonSize + kButtonGap;
    }
    const float leftGroupEnd = leftX - kButtonGap;
    leftX = leftGroupEnd + kGroupGap;
    DrawToolbarSeparator(drawList, leftX - 4.5F, toolbar, separatorColor);

    struct WorkspaceTab {
        std::string_view label;
        float width;
        bool active;
        ui_theme::EditorIconRole iconRole;
    };
    constexpr std::array workspaceTabs{
        WorkspaceTab{"Scene", 84.0F, true, ui_theme::EditorIconRole::EditorScene},
        WorkspaceTab{"Materials", 104.0F, false, ui_theme::EditorIconRole::EditorMaterials},
        WorkspaceTab{"Animation", 110.0F, false, ui_theme::EditorIconRole::EditorAnimation},
        WorkspaceTab{"Profiler", 92.0F, false, ui_theme::EditorIconRole::EditorProfiler},
    };
    constexpr float kTabGap = 2.0F;

    struct UtilityButton {
        std::string_view label;
        float width;
        bool emphasized;
    };
    constexpr std::array utilityButtons{
        UtilityButton{"Run Target", 92.0F, true},        UtilityButton{"Debug", 58.0F, false},
        UtilityButton{"Source Control", 104.0F, false},  UtilityButton{"Task Center", 88.0F, false},
        UtilityButton{"Editor Settings", 104.0F, false},
    };
    constexpr float kUtilityGap = 2.0F;
    constexpr float kUtilityGroupBreak = 10.0F;
    float utilityWidth = 0.0F;
    for (const auto& button : utilityButtons) {
        utilityWidth += button.width;
    }
    utilityWidth +=
        kUtilityGap * static_cast<float>(utilityButtons.size() - 1) + kUtilityGroupBreak;
    const float utilityX = toolbar.x + toolbar.width - 8.0F - utilityWidth;

    float tabX = leftX + 4.0F;
    const float tabY = toolbar.y + 3.0F;
    constexpr float kTabHeight = 28.0F;
    for (const auto& tab : workspaceTabs) {
        const EditorUiPreviewRect tabRect{tabX, tabY, tab.width, kTabHeight};
        const bool hovered = Contains(tabRect, mouse);
        if (hovered && !tab.active) {
            drawList.AddRectFilled(ToMin(tabRect), ToMax(tabRect), palette.controlHover, 3.0F);
        }
        const ImU32 tabText =
            tab.active ? palette.accent : (hovered ? palette.text : palette.secondary);
        constexpr float kWorkspaceIconSize = 20.0F;
        constexpr float kWorkspaceIconGap = 6.0F;
        constexpr float kWorkspaceFontSize = 12.5F;
        const ImVec2 textSize = MeasureText(tab.label, kWorkspaceFontSize);
        const float contentWidth = kWorkspaceIconSize + kWorkspaceIconGap + textSize.x;
        const float contentX = tabRect.x + (tabRect.width - contentWidth) * 0.5F;
        const EditorUiPreviewRect iconRect{
            contentX,
            tabRect.y + (tabRect.height - kWorkspaceIconSize) * 0.5F,
            kWorkspaceIconSize,
            kWorkspaceIconSize,
        };
        auto iconDrawn = DrawAtlasIcon(canvas, context, tab.iconRole, iconRect, 0xFFFFFFFFU);
        if (iconDrawn.IsErr()) {
            return iconDrawn;
        }
        drawList.AddText(ImGui::GetFont(), kWorkspaceFontSize,
                         {contentX + kWorkspaceIconSize + kWorkspaceIconGap,
                          tabRect.y + (tabRect.height - textSize.y) * 0.5F},
                         tabText, tab.label.data(), tab.label.data() + tab.label.size());
        if (tab.active) {
            const float indicatorWidth = contentWidth + 8.0F;
            const float indicatorX = tabRect.x + (tabRect.width - indicatorWidth) * 0.5F;
            const float indicatorY = toolbar.y + toolbar.height - 2.0F;
            drawList.AddLine({indicatorX, indicatorY}, {indicatorX + indicatorWidth, indicatorY},
                             palette.accent, 2.0F);
        }
        tabX += tab.width + kTabGap;
    }

    float utilityButtonX = utilityX;
    const float utilityY = toolbar.y + 4.0F;
    constexpr float kUtilityHeight = 26.0F;
    for (std::size_t index = 0; index < utilityButtons.size(); ++index) {
        if (index == 2) {
            DrawToolbarSeparator(drawList, utilityButtonX + 3.0F, toolbar, separatorColor);
            utilityButtonX += kUtilityGroupBreak;
        }
        const auto& button = utilityButtons[index];
        DrawToolbarTextButton(drawList, {utilityButtonX, utilityY, button.width, kUtilityHeight},
                              button.label, palette, button.emphasized);
        utilityButtonX += button.width + kUtilityGap;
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
    const float separatorX = chrome.brand.x + chrome.brand.width - 3.5F;
    drawList.AddLine({separatorX, chrome.brand.y + 0.5F},
                     {separatorX, chrome.brand.y + chrome.brand.height - 0.5F},
                     WithAlpha(palette.border, 180), 0.5F);

    const ImU32 projectIconTint =
        Contains(chrome.project, mouse) ? palette.text : palette.secondary;
    auto projectFolder = DrawAtlasIcon(
        canvas, context, ui_theme::EditorIconRole::ProjectManagerOpenFolder,
        {chrome.project.x + 10.0F, chrome.project.y + 9.0F, 14.0F, 14.0F}, projectIconTint);
    if (projectFolder.IsErr()) {
        return projectFolder;
    }
    auto projectChevron = DrawAtlasIcon(
        canvas, context, ui_theme::EditorIconRole::ProjectManagerSortChevron,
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

    PreviewPalette palette;
    auto chromePaletteResult = ResolvePreviewChromePalette(dguiFrame);
    if (chromePaletteResult.IsErr()) {
        ImGui::End();
        return Result<void>::Err(std::move(chromePaletteResult).TakeError());
    }
    const auto chromePalette = chromePaletteResult.Unwrap();
    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled({0.0F, 0.0F}, io.DisplaySize, palette.canvas);
    FillChromeRegion(drawList, layout.titleBar, chromePalette.background);
    FillRegion(drawList, layout.contextToolbar, palette.toolbar, palette.border);
    FillRegion(drawList, layout.toolRail, palette.panel, palette.border);
    FillRegion(drawList, layout.contextDeck, palette.panel, palette.border);
    FillRegion(drawList, layout.viewport, palette.viewport, palette.borderStrong);
    FillRegion(drawList, layout.viewportToolbar, palette.panelRaised, palette.border);
    FillRegion(drawList, layout.scenePanel, palette.panel, palette.border);
    FillRegion(drawList, layout.rightPanelSplitter, palette.borderStrong, palette.borderStrong);
    FillRegion(drawList, layout.contextInspector, palette.panel, palette.border);
    FillRegion(drawList, layout.workTray, palette.panelRaised, palette.borderStrong);
    FillRegion(drawList, layout.statusBar, palette.chrome, palette.borderStrong);

    const bool projectHovered = Contains(chromeGeometry.project, ImGui::GetIO().MousePos);
    drawList.AddRectFilled(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                           projectHovered ? chromePalette.controlHover : chromePalette.control,
                           3.0F);
    drawList.AddRect(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                     chromePalette.border, 3.0F);
    DrawLabel(drawList, chromeGeometry.menus,
              "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
              chromePalette.secondary, 6.0F);
    DrawCenteredLabel(drawList, chromeGeometry.document, "foundry_blockout.ductscene  *",
                      chromePalette.secondary, 13.0F);
    DrawLabel(drawList, chromeGeometry.project, "Foundry Prototype", chromePalette.text, 31.0F,
              12.0F);

    auto globalToolbar =
        DrawGlobalToolbar(dguiFrame, drawList, layout.globalToolbar, chromePalette);
    if (globalToolbar.IsErr()) {
        ImGui::End();
        return globalToolbar;
    }
    DrawLabel(drawList, layout.contextToolbar,
              "OBJECT  GEOMETRY  |  TRANSFORM  WORLD  LOCAL  PIVOT  CENTER  |  VERTEX  EDGE  FACE  "
              "|  NORMAL  LOCAL  |  SNAP  X-RAY  LOCK SELECTION",
              palette.textMuted);
    DrawToolRailLabel(drawList, layout.toolRail, palette.textMuted);
    DrawLabel(drawList, layout.contextDeck, "CONTEXT DECK", palette.text);
    DrawCenteredLabel(drawList, layout.viewport, "VIEWPORT AREA", palette.textMuted);
    DrawLabel(drawList, layout.viewportToolbar,
              "PERSPECTIVE    LIT    SHOW    CAMERA        PLAY  PAUSE  STOP    SINGLE",
              palette.textMuted);
    DrawLabel(drawList, layout.scenePanel, "SCENE    LAYERS    SETS", palette.text);
    DrawLabel(drawList, layout.contextInspector, "CONTEXT INSPECTOR", palette.text);
    DrawLabel(drawList, layout.workTray, "ASSETS    CONSOLE    OUTPUT", palette.text);
    DrawLabel(drawList, layout.statusBar,
              "SELECT  |  OBJECT  |  WORLD    GRID 10 cm    ANGLE 15 deg        VULKAN  |  SHADERS "
              "|  MEMORY  |  FPS        COMMAND PALETTE",
              palette.textMuted);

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
