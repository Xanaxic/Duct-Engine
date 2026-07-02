#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <algorithm>

namespace duct::editor_widgets {

namespace {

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
    const float buttonWidth = static_cast<float>(desc.buttonWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float stripWidth = std::min(width, buttonWidth * 3.0F);
    const ImVec2 origin = viewport->Pos;
    const ImU32 button = ImGui::GetColorU32(ImGuiCol_Button);
    const ImU32 buttonHovered = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);

    DrawChromeButtonGlyph(*drawList, ImVec2{origin.x + width - (buttonWidth * 3.0F), origin.y},
                          buttonWidth, height, "-", button, text);
    DrawChromeButtonGlyph(*drawList, ImVec2{origin.x + width - (buttonWidth * 2.0F), origin.y},
                          buttonWidth, height, "+", button, text);
    DrawChromeButtonGlyph(*drawList, ImVec2{origin.x + width - buttonWidth, origin.y}, buttonWidth,
                          height, "x", buttonHovered, text);

    return Result<DuctWindowChromeButtonStripResult>::Ok(DuctWindowChromeButtonStripResult{
        .x = origin.x + width - stripWidth,
        .y = origin.y,
        .width = stripWidth,
        .height = height,
    });
}

} // namespace duct::editor_widgets
