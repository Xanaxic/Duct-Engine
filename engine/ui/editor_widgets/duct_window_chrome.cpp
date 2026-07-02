#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <algorithm>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ToImGuiPos(const ImVec2& origin, const DuctWindowChromeRect& rect) noexcept
    -> ImVec2 {
    return ImVec2{origin.x + rect.x, origin.y + rect.y};
}

void DrawChromeButtonGlyph(ImDrawList& drawList, const ImVec2& topLeft, float width, float height,
                           const char* glyph, ImU32 background, ImU32 foreground) {
    const ImVec2 bottomRight{topLeft.x + width, topLeft.y + height};
    drawList.AddRectFilled(topLeft, bottomRight, background);
    const ImVec2 textSize = ImGui::CalcTextSize(glyph);
    const ImVec2 textPos{topLeft.x + ((width - textSize.x) * 0.5F),
                         topLeft.y + ((height - textSize.y) * 0.5F)};
    drawList.AddText(textPos, foreground, glyph);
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
    const ImU32 button = ImGui::GetColorU32(ImGuiCol_Button);
    const ImU32 buttonHovered = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);

    const DuctWindowChromeRect titleBar{.x = 0.0F, .y = 0.0F, .width = width, .height = height};
    const DuctWindowChromeRect strip{.x = stripX, .y = 0.0F, .width = stripWidth, .height = height};
    const DuctWindowChromeRect minimize{.x = stripX,
                                        .y = 0.0F,
                                        .width = buttonWidth,
                                        .height = height};
    const DuctWindowChromeRect maximize{.x = stripX + buttonWidth,
                                        .y = 0.0F,
                                        .width = buttonWidth,
                                        .height = height};
    const DuctWindowChromeRect close{.x = stripX + (buttonWidth * 2.0F),
                                     .y = 0.0F,
                                     .width = buttonWidth,
                                     .height = height};

    const auto drawButton = [&](const DuctWindowChromeRect& rect, const char* glyph) {
        const ImVec2 topLeft = ToImGuiPos(origin, rect);
        const ImVec2 bottomRight{topLeft.x + rect.width, topLeft.y + rect.height};
        const bool hovered = ImGui::IsMouseHoveringRect(topLeft, bottomRight, false);
        DrawChromeButtonGlyph(*drawList, topLeft, rect.width, rect.height, glyph,
                              hovered ? buttonHovered : button, text);
    };

    drawButton(minimize, "-");
    drawButton(maximize, "+");
    drawButton(close, "x");

    return Result<DuctWindowChromeButtonStripResult>::Ok(DuctWindowChromeButtonStripResult{
        .titleBarRect = titleBar,
        .buttonStripRect = strip,
        .minimizeButtonRect = minimize,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    });
}

} // namespace duct::editor_widgets
