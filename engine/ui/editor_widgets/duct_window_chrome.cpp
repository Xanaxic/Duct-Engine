#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ToImGuiPos(const ImVec2& origin, const DuctWindowChromeRect& rect) noexcept
    -> ImVec2 {
    return ImVec2{origin.x + rect.x, origin.y + rect.y};
}

[[nodiscard]] auto ToImU32(float r, float g, float b, float a = 1.0F) noexcept -> ImU32 {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{r, g, b, a});
}

[[nodiscard]] auto ToImU32Srgb(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                               float a = 1.0F) noexcept -> ImU32 {
    const math::float4 color = imgui_theme::MakeLinearColorFromSrgb8(r, g, b, a);
    return ImGui::ColorConvertFloat4ToU32(ImVec4{color.x, color.y, color.z, color.w});
}

[[nodiscard]] auto IsFontRoleValid(imgui_theme::EditorFontRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < imgui_theme::kEditorFontRoleCount;
}

[[nodiscard]] auto ResolveFontBinding(const ui_runtime::UiDrawContext& ui,
                                      imgui_theme::EditorFontRole role, const char* owner)
    -> Result<imgui_theme::EditorFontBinding> {
    if (ui.theme == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": theme store is unavailable");
    }
    const imgui_theme::EditorThemeRuntimeTokens* theme = ui.theme->Current();
    if (theme == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": theme store is empty");
    }
    if (!IsFontRoleValid(role)) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font role out of range");
    }

    const imgui_theme::EditorFontBinding binding = theme->fonts[static_cast<std::size_t>(role)];
    if (binding.font == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font binding is null");
    }
    if (!std::isfinite(binding.sizePx) || binding.sizePx <= 0.0F) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font size must be positive");
    }
    return Result<imgui_theme::EditorFontBinding>::Ok(binding);
}

class ScopedFontBinding {
  public:
    ScopedFontBinding(const imgui_theme::EditorFontBinding& binding, float sizePx) {
        ImGui::PushFont(binding.font, sizePx);
    }
    ~ScopedFontBinding() { ImGui::PopFont(); }

    ScopedFontBinding(const ScopedFontBinding&) = delete;
    auto operator=(const ScopedFontBinding&) -> ScopedFontBinding& = delete;
    ScopedFontBinding(ScopedFontBinding&&) = delete;
    auto operator=(ScopedFontBinding&&) -> ScopedFontBinding& = delete;
};

[[nodiscard]] auto DrawTextWithFont(ImDrawList& drawList, const ui_runtime::UiDrawContext& ui,
                                    imgui_theme::EditorFontRole role, const char* text,
                                    const ImVec2& pos, float sizePx, ImU32 color, const char* owner)
    -> Result<ImVec2> {
    auto binding = ResolveFontBinding(ui, role, owner);
    if (binding.IsErr()) {
        return Result<ImVec2>::Err(binding.GetError(), std::string(binding.GetMessage()));
    }
    const ScopedFontBinding scopedFont{binding.Unwrap(), sizePx};
    drawList.AddText(pos, color, text);
    return Result<ImVec2>::Ok(ImGui::CalcTextSize(text));
}

[[nodiscard]] auto ResolveIconDesc(const ui_runtime::UiDrawContext& ui,
                                   imgui_theme::EditorIconRole role, const char* owner,
                                   float framebufferScale = 1.0F)
    -> Result<ui_runtime::UiIconDesc> {
    if (ui.icons == nullptr) {
        return Result<ui_runtime::UiIconDesc>::Err(ErrorCode::InvalidData,
                                                   std::string(owner) + " requires icon registry");
    }
    auto icon = ui.icons->Icon(role, framebufferScale);
    if (icon.IsErr()) {
        return Result<ui_runtime::UiIconDesc>::Err(
            icon.GetError(),
            std::string(owner) + " icon unavailable: " + std::string(icon.GetMessage()));
    }
    return icon;
}

[[nodiscard]] auto DrawIcon(ImDrawList& drawList, const ui_runtime::UiDrawContext& ui,
                            imgui_theme::EditorIconRole role, const ImVec2& min, const ImVec2& max,
                            ImU32 tint, const char* owner, float framebufferScale = 1.0F)
    -> Result<void> {
    auto icon = ResolveIconDesc(ui, role, owner, framebufferScale);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), std::string(icon.GetMessage()));
    }
    const ui_runtime::UiIconDesc desc = icon.Unwrap();
    drawList.AddImage(static_cast<ImTextureID>(desc.textureId), min, max,
                      ImVec2{desc.uv.u0, desc.uv.v0}, ImVec2{desc.uv.u1, desc.uv.v1}, tint);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawBrand(ImDrawList& drawList, const ui_runtime::UiDrawContext& ui,
                             const ImVec2& origin, float height) -> Result<void> {
    constexpr float kLogoSize = 44.0F;
    constexpr float kLogoX = 8.0F;
    constexpr float kWordmarkGap = 8.0F;
    constexpr float kWordmarkHeight = 20.0F;
    constexpr float kTitleGap = 20.0F;
    const float framebufferScale = ImGui::GetIO().DisplayFramebufferScale.x;
    const float logoY = (height - kLogoSize) * 0.5F;
    const ImVec2 logoMin{origin.x + kLogoX, origin.y + logoY};
    const ImVec2 logoMax{logoMin.x + kLogoSize, logoMin.y + kLogoSize};
    auto logo = DrawIcon(drawList, ui, imgui_theme::EditorIconRole::DuctLogo, logoMin, logoMax,
                         IM_COL32_WHITE, "DuctWindowChrome brand", framebufferScale);
    if (logo.IsErr()) {
        return logo;
    }

    auto wordmarkIcon = ResolveIconDesc(ui, imgui_theme::EditorIconRole::DuctWordmark,
                                        "DuctWindowChrome brand", framebufferScale);
    if (wordmarkIcon.IsErr()) {
        return Result<void>::Err(wordmarkIcon.GetError(), std::string(wordmarkIcon.GetMessage()));
    }
    const ui_runtime::UiIconDesc wordmark = wordmarkIcon.Unwrap();
    const float wordmarkAspect =
        static_cast<float>(wordmark.pixelWidth) / static_cast<float>(wordmark.pixelHeight);
    const float wordmarkWidth = kWordmarkHeight * wordmarkAspect;
    const ImVec2 wordmarkMin{logoMax.x + kWordmarkGap,
                             origin.y + ((height - kWordmarkHeight) * 0.5F)};
    const ImVec2 wordmarkMax{wordmarkMin.x + wordmarkWidth, wordmarkMin.y + kWordmarkHeight};
    drawList.AddImage(static_cast<ImTextureID>(wordmark.textureId), wordmarkMin, wordmarkMax,
                      ImVec2{wordmark.uv.u0, wordmark.uv.v0},
                      ImVec2{wordmark.uv.u1, wordmark.uv.v1}, IM_COL32_WHITE);

    const char* title = "Project Manager";
    auto titleBinding =
        ResolveFontBinding(ui, imgui_theme::EditorFontRole::Title, "DuctWindowChrome title");
    if (titleBinding.IsErr()) {
        return Result<void>::Err(titleBinding.GetError(), std::string(titleBinding.GetMessage()));
    }
    const float titleSize = titleBinding.Unwrap().sizePx;
    const ImVec2 titlePos{wordmarkMax.x + kTitleGap, origin.y + ((height - titleSize) * 0.5F)};
    auto titleResult =
        DrawTextWithFont(drawList, ui, imgui_theme::EditorFontRole::Title, title, titlePos,
                         titleSize, ToImU32Srgb(188, 188, 194), "DuctWindowChrome title");
    if (titleResult.IsErr()) {
        return Result<void>::Err(titleResult.GetError(), std::string(titleResult.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawChromeButtonIcon(ImDrawList& drawList, const ui_runtime::UiDrawContext& ui,
                                        imgui_theme::EditorIconRole role, const ImVec2& topLeft,
                                        float width, float height, ImU32 background,
                                        ImU32 foreground) -> Result<void> {
    const ImVec2 bottomRight{topLeft.x + width, topLeft.y + height};
    if (background != 0) {
        drawList.AddRectFilled(topLeft, bottomRight, background);
    }
    constexpr float kIconSize = 28.0F;
    const ImVec2 iconMin{topLeft.x + ((width - kIconSize) * 0.5F),
                         topLeft.y + ((height - kIconSize) * 0.5F)};
    const ImVec2 iconMax{iconMin.x + kIconSize, iconMin.y + kIconSize};
    return DrawIcon(drawList, ui, role, iconMin, iconMax, foreground, "DuctWindowChrome button");
}

} // namespace

auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult> {
    if (desc.logicalWidth == 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires non-zero width");
    }
    if (desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires positive button metrics");
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires a live ImGui context");
    }

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport == nullptr) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires a main viewport");
    }
    auto* drawList = ImGui::GetForegroundDrawList(viewport);
    if (drawList == nullptr) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires a foreground draw list");
    }

    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float requestedButtonWidth = static_cast<float>(desc.buttonWidth);
    const float stripWidth = std::min(width, requestedButtonWidth * 3.0F);
    const float buttonWidth = stripWidth / 3.0F;
    const float stripX = width - stripWidth;
    const ImVec2 origin = viewport->Pos;
    const ImU32 titleBarColor = ToImU32Srgb(19, 19, 18);
    const ImU32 topHighlight = ToImU32Srgb(38, 38, 38, 0.32F);
    const ImU32 bottomRim = ToImU32Srgb(30, 31, 32, 0.78F);
    const ImU32 button = 0;
    const ImU32 buttonHovered = ToImU32Srgb(255, 255, 255, 0.08F);
    const ImU32 closeHovered = ToImU32Srgb(208, 48, 38, 0.92F);
    const ImU32 text = ToImU32Srgb(232, 232, 236);

    const DuctWindowChromeRect titleBar{.x = 0.0F, .y = 0.0F, .width = width, .height = height};
    const DuctWindowChromeRect strip{.x = stripX, .y = 0.0F, .width = stripWidth, .height = height};
    const DuctWindowChromeRect minimize{
        .x = stripX, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect maximize{
        .x = stripX + buttonWidth, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect close{
        .x = stripX + (buttonWidth * 2.0F), .y = 0.0F, .width = buttonWidth, .height = height};

    const ImVec2 titleMin = origin;
    const ImVec2 titleMax{origin.x + width, origin.y + height};
    drawList->AddRectFilled(titleMin, titleMax, titleBarColor);
    drawList->AddLine(ImVec2{origin.x + 1.0F, origin.y + 1.0F},
                      ImVec2{origin.x + width - 1.0F, origin.y + 1.0F}, topHighlight);
    drawList->AddLine(ImVec2{origin.x, origin.y + height - 1.0F},
                      ImVec2{origin.x + width, origin.y + height - 1.0F}, bottomRim);

    if (desc.drawBrand) {
        if (desc.ui == nullptr) {
            return Result<DuctWindowChromeButtonStripResult>::Err(
                ErrorCode::InvalidData, "DuctWindowChromeButtonStrip brand requires UiDrawContext");
        }
        auto brand = DrawBrand(*drawList, *desc.ui, origin, height);
        if (brand.IsErr()) {
            return Result<DuctWindowChromeButtonStripResult>::Err(brand.GetError(),
                                                                  std::string(brand.GetMessage()));
        }
    }

    const auto drawButton = [&](const DuctWindowChromeRect& rect, imgui_theme::EditorIconRole role,
                                bool closeButton) -> Result<void> {
        const ImVec2 topLeft = ToImGuiPos(origin, rect);
        const ImVec2 bottomRight{topLeft.x + rect.width, topLeft.y + rect.height};
        const bool hovered = ImGui::IsMouseHoveringRect(topLeft, bottomRight, false);
        if (!desc.drawButtons) {
            return Result<void>::Ok();
        }
        if (desc.ui == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctWindowChromeButtonStrip buttons require UiDrawContext");
        }
        return DrawChromeButtonIcon(*drawList, *desc.ui, role, topLeft, rect.width, rect.height,
                                    hovered ? (closeButton ? closeHovered : buttonHovered) : button,
                                    text);
    };

    if (auto result = drawButton(minimize, imgui_theme::EditorIconRole::ChromeMinimize, false);
        result.IsErr()) {
        return Result<DuctWindowChromeButtonStripResult>::Err(result.GetError(),
                                                              std::string(result.GetMessage()));
    }
    const imgui_theme::EditorIconRole maximizeRole =
        desc.isMaximized ? imgui_theme::EditorIconRole::ChromeUnmaximize
                         : imgui_theme::EditorIconRole::ChromeMaximize;
    if (auto result = drawButton(maximize, maximizeRole, false); result.IsErr()) {
        return Result<DuctWindowChromeButtonStripResult>::Err(result.GetError(),
                                                              std::string(result.GetMessage()));
    }
    if (auto result = drawButton(close, imgui_theme::EditorIconRole::ChromeClose, true);
        result.IsErr()) {
        return Result<DuctWindowChromeButtonStripResult>::Err(result.GetError(),
                                                              std::string(result.GetMessage()));
    }

    return Result<DuctWindowChromeButtonStripResult>::Ok(DuctWindowChromeButtonStripResult{
        .titleBarRect = titleBar,
        .buttonStripRect = strip,
        .minimizeButtonRect = minimize,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    });
}

} // namespace duct::editor_widgets
