#include "labs/ui/tool_shell_reference/ui_tool_shell_reference_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "labs/ui/tool_shell_reference/runtime/ui_tool_shell_reference_runtime_host.h"
#include "labs/ui/tool_shell_reference/ui_tool_shell_reference_app_state.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::ui_tool_shell_reference {

namespace {

constexpr log::Category kLogCategory{"UiToolShellReference"};

struct ShellColor {
    static constexpr ImU32 AppBg = IM_COL32(3, 3, 3, 255);
    static constexpr ImU32 PanelBg = IM_COL32(4, 4, 4, 255);
    static constexpr ImU32 PanelAlt = IM_COL32(5, 5, 5, 255);
    static constexpr ImU32 PanelRaised = IM_COL32(6, 6, 6, 255);
    static constexpr ImU32 PanelInset = IM_COL32(2, 2, 2, 255);
    static constexpr ImU32 BorderSubtle = IM_COL32(8, 8, 8, 255);
    static constexpr ImU32 BorderStrong = IM_COL32(13, 13, 13, 255);
    static constexpr ImU32 TextPrimary = IM_COL32(230, 232, 235, 255);
    static constexpr ImU32 TextSecondary = IM_COL32(168, 173, 181, 255);
    static constexpr ImU32 TextMuted = IM_COL32(107, 112, 121, 255);
    static constexpr ImU32 TextDisabled = IM_COL32(74, 78, 86, 255);
    static constexpr ImU32 Accent = IM_COL32(249, 31, 1, 255);
    static constexpr ImU32 AccentSubtle = IM_COL32(249, 31, 1, 140);
    static constexpr ImU32 AccentRow = IM_COL32(249, 31, 1, 88);
    static constexpr ImU32 Success = IM_COL32(95, 168, 90, 255);
    static constexpr ImU32 Warning = IM_COL32(214, 162, 46, 255);
    static constexpr ImU32 Error = IM_COL32(210, 90, 78, 255);
    static constexpr ImU32 Info = IM_COL32(78, 134, 200, 255);
};

[[nodiscard]] auto ColorU32ToVec4(ImU32 color) noexcept -> ImVec4 {
    return ImGui::ColorConvertU32ToFloat4(color);
}

[[nodiscard]] auto ValidateContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Tool Shell Reference requires a Window");
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ForcedStateLabel(int index) noexcept -> const char* {
    constexpr const char* kLabels[] = {"Idle",     "Hover",    "Pressed",
                                       "Disabled", "Selected", "Focused"};
    if (index < 0 || index >= IM_ARRAYSIZE(kLabels)) {
        return "Idle";
    }
    return kLabels[index];
}

void ApplyShellStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0F;
    style.ChildRounding = 0.0F;
    style.FrameRounding = 5.0F;
    style.PopupRounding = 8.0F;
    style.ScrollbarRounding = 5.0F;
    style.GrabRounding = 5.0F;
    style.WindowBorderSize = 0.0F;
    style.ChildBorderSize = 1.0F;
    style.FrameBorderSize = 1.0F;
    style.WindowPadding = ImVec2(0.0F, 0.0F);
    style.FramePadding = ImVec2(8.0F, 5.0F);
    style.ItemSpacing = ImVec2(8.0F, 8.0F);
    style.ItemInnerSpacing = ImVec2(8.0F, 4.0F);
    style.ScrollbarSize = 10.0F;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = ColorU32ToVec4(ShellColor::TextPrimary);
    colors[ImGuiCol_TextDisabled] = ColorU32ToVec4(ShellColor::TextDisabled);
    colors[ImGuiCol_WindowBg] = ColorU32ToVec4(ShellColor::AppBg);
    colors[ImGuiCol_ChildBg] = ColorU32ToVec4(ShellColor::PanelBg);
    colors[ImGuiCol_PopupBg] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_Border] = ColorU32ToVec4(ShellColor::BorderSubtle);
    colors[ImGuiCol_FrameBg] = ColorU32ToVec4(ShellColor::PanelInset);
    colors[ImGuiCol_FrameBgHovered] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_FrameBgActive] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_TitleBg] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_TitleBgActive] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_Button] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_ButtonHovered] = ColorU32ToVec4(ShellColor::BorderStrong);
    colors[ImGuiCol_ButtonActive] = ColorU32ToVec4(ShellColor::Accent);
    colors[ImGuiCol_Header] = ColorU32ToVec4(ShellColor::AccentSubtle);
    colors[ImGuiCol_HeaderHovered] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_HeaderActive] = ColorU32ToVec4(ShellColor::AccentSubtle);
    colors[ImGuiCol_CheckMark] = ColorU32ToVec4(ShellColor::Accent);
    colors[ImGuiCol_SliderGrab] = ColorU32ToVec4(ShellColor::Accent);
    colors[ImGuiCol_SliderGrabActive] = ColorU32ToVec4(ShellColor::Accent);
    colors[ImGuiCol_ScrollbarBg] = ColorU32ToVec4(ShellColor::PanelInset);
    colors[ImGuiCol_ScrollbarGrab] = ColorU32ToVec4(ShellColor::BorderStrong);
    colors[ImGuiCol_ScrollbarGrabHovered] = ColorU32ToVec4(ShellColor::AccentRow);
    colors[ImGuiCol_ScrollbarGrabActive] = ColorU32ToVec4(ShellColor::AccentSubtle);
    colors[ImGuiCol_Separator] = ColorU32ToVec4(ShellColor::BorderSubtle);
    colors[ImGuiCol_ResizeGrip] = ColorU32ToVec4(ShellColor::BorderStrong);
    colors[ImGuiCol_ResizeGripHovered] = ColorU32ToVec4(ShellColor::Accent);
    colors[ImGuiCol_TableHeaderBg] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_TableBorderStrong] = ColorU32ToVec4(ShellColor::BorderSubtle);
    colors[ImGuiCol_TableBorderLight] = ColorU32ToVec4(ShellColor::BorderSubtle);
    colors[ImGuiCol_TableRowBg] = ColorU32ToVec4(ShellColor::PanelBg);
    colors[ImGuiCol_TableRowBgAlt] = ColorU32ToVec4(ShellColor::PanelAlt);
    colors[ImGuiCol_Tab] = ColorU32ToVec4(ShellColor::PanelRaised);
    colors[ImGuiCol_TabHovered] = ColorU32ToVec4(ShellColor::BorderStrong);
    colors[ImGuiCol_TabSelected] = ColorU32ToVec4(ShellColor::AccentSubtle);
}

void TextColoredU32(ImU32 color, const char* text) {
    ImGui::TextColored(ColorU32ToVec4(color), "%s", text);
}

void SameLineSeparator() {
    ImGui::SameLine();
    TextColoredU32(ShellColor::TextMuted, "|");
    ImGui::SameLine();
}

void PanelBegin(const char* title, ImVec2 size = ImVec2(0.0F, 0.0F)) {
    ImGui::BeginChild(title, size, true, ImGuiWindowFlags_NoCollapse);
    const ImVec2 windowMin = ImGui::GetWindowPos();
    const ImVec2 windowMax(windowMin.x + ImGui::GetWindowWidth(),
                           windowMin.y + ImGui::GetWindowHeight());
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(windowMin, windowMax, ShellColor::PanelBg);
    drawList->AddRectFilled(min, ImVec2(min.x + width, min.y + 28.0F), ShellColor::PanelRaised);
    drawList->AddLine(ImVec2(min.x, min.y + 28.0F), ImVec2(min.x + width, min.y + 28.0F),
                      ShellColor::BorderSubtle);
    ImGui::SetCursorScreenPos(ImVec2(min.x + 12.0F, min.y + 6.0F));
    TextColoredU32(ShellColor::TextSecondary, title);
    ImGui::SetCursorScreenPos(ImVec2(min.x, min.y + 32.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F, 8.0F));
    ImGui::BeginChild("##PanelBody", ImVec2(0.0F, 0.0F), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::Indent(4.0F);
}

void PanelEnd() {
    ImGui::Unindent(4.0F);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void SectionLabel(const char* label) {
    ImGui::Spacing();
    TextColoredU32(ShellColor::TextSecondary, label);
}

void DrawSelectedRowAccent() {
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, ShellColor::AccentRow);
    drawList->AddRectFilled(min, ImVec2(min.x + 2.0F, max.y), ShellColor::Accent);
}

bool SelectableRow(const char* label, bool selected) {
    const bool clicked = ImGui::Selectable(label, selected, 0, ImVec2(0.0F, 24.0F));
    if (selected) {
        DrawSelectedRowAccent();
    }
    return clicked;
}

void DisabledRow(const char* label) {
    ImGui::BeginDisabled();
    ImGui::Selectable(label, false, 0, ImVec2(0.0F, 24.0F));
    ImGui::EndDisabled();
}

void DrawFieldLabel(const char* label) {
    TextColoredU32(ShellColor::TextSecondary, label);
}

bool DrawFullWidthInput(const char* label, char* buffer, std::size_t bufferSize) {
    DrawFieldLabel(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.0F);
    const bool changed = ImGui::InputText("##value", buffer, bufferSize);
    ImGui::PopID();
    return changed;
}

bool DrawFullWidthMultilineInput(const char* label, char* buffer, std::size_t bufferSize,
                                 float height) {
    DrawFieldLabel(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.0F);
    const bool changed =
        ImGui::InputTextMultiline("##value", buffer, bufferSize, ImVec2(-1.0F, height));
    ImGui::PopID();
    return changed;
}

bool DrawFullWidthCombo(const char* label, int* currentItem, const char* const items[],
                        int itemCount) {
    DrawFieldLabel(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.0F);
    const bool changed = ImGui::Combo("##value", currentItem, items, itemCount);
    ImGui::PopID();
    return changed;
}

void DrawWrappedReadOnly(const char* label, const char* value) {
    DrawFieldLabel(label);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    TextColoredU32(ShellColor::TextMuted, value);
    ImGui::PopTextWrapPos();
}

void DrawMenuBar() {
    ImGui::BeginChild("MENU BAR", ImVec2(0.0F, 28.0F), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 min = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        min, ImVec2(min.x + ImGui::GetContentRegionAvail().x, min.y + 28.0F), ShellColor::AppBg);
    ImGui::SetCursorScreenPos(ImVec2(min.x + 12.0F, min.y + 6.0F));
    TextColoredU32(ShellColor::TextMuted, "MENU BAR");
    ImGui::SameLine(96.0F);
    ImGui::TextUnformatted("File");
    ImGui::SameLine();
    ImGui::TextUnformatted("Edit");
    ImGui::SameLine();
    ImGui::TextUnformatted("View");
    ImGui::SameLine();
    ImGui::TextUnformatted("Asset");
    ImGui::SameLine();
    ImGui::TextUnformatted("Help");
    ImGui::EndChild();
}

void DrawToolBar(UiToolShellReferenceAppState& state) {
    ImGui::BeginChild("TOOL BAR", ImVec2(0.0F, 44.0F), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 min = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        min, ImVec2(min.x + ImGui::GetContentRegionAvail().x, min.y + 44.0F),
        ShellColor::PanelRaised);
    ImGui::SetCursorScreenPos(ImVec2(min.x + 12.0F, min.y + 8.0F));

    ImGui::BeginDisabled();
    ImGui::Button("New", ImVec2(56.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Open", ImVec2(56.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Save", ImVec2(56.0F, 28.0F));
    ImGui::EndDisabled();

    SameLineSeparator();
    ImGui::BeginDisabled();
    ImGui::Button("Undo", ImVec2(56.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Redo", ImVec2(56.0F, 28.0F));
    ImGui::EndDisabled();

    SameLineSeparator();
    ImGui::BeginDisabled();
    ImGui::Button("Validate", ImVec2(76.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Preview", ImVec2(72.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Export", ImVec2(64.0F, 28.0F));
    ImGui::EndDisabled();

    const char* status = "Workbench Shell Reference  -  Visual Only";
    const float statusWidth = ImGui::CalcTextSize(status).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - statusWidth - 24.0F);
    TextColoredU32(ShellColor::TextSecondary, status);
    (void)state;
    ImGui::EndChild();
}

void DrawLibrary(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("LIBRARY", size);
    static std::array<char, 64> search{};
    DrawFieldLabel("Search");
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputText("##SearchAssets", search.data(), search.size());
    const char* filters[] = {"All", "Style Kit", "Component", "Surface", "Template", "Icon"};
    static int filter = 0;
    DrawFullWidthCombo("Filter", &filter, filters, IM_ARRAYSIZE(filters));

    SectionLabel("Style Kits");
    SelectableRow("Graphite", true);
    ImGui::Indent(12.0F);
    DisabledRow("Colors");
    DisabledRow("Spacing");
    DisabledRow("Radius");
    DisabledRow("Typography");
    ImGui::Indent(12.0F);
    DisabledRow("Body");
    DisabledRow("Label");
    DisabledRow("Button");
    ImGui::Unindent(24.0F);

    SectionLabel("Components");
    if (SelectableRow("Button",
                      state.selection == UiToolShellReferenceSelectionKind::DocumentRoot)) {
        state.selection = UiToolShellReferenceSelectionKind::DocumentRoot;
    }
    DisabledRow("Card");
    DisabledRow("SearchBox");

    SectionLabel("Surfaces");
    DisabledRow("ProjectManager");

    SectionLabel("Templates");
    DisabledRow("Dialog");

    SectionLabel("Icons");
    ImGui::BeginChild("IconGrid", ImVec2(0.0F, 92.0F), true);
    const char* icons[] = {"Search", "Plus", "Gear", "Folder", "Close", "Refresh"};
    constexpr float kIconButtonWidth = 72.0F;
    constexpr float kIconButtonHeight = 24.0F;
    const float iconAreaWidth = ImGui::GetContentRegionAvail().x;
    const int columns = std::max(1, static_cast<int>(iconAreaWidth / (kIconButtonWidth + 8.0F)));
    for (int index = 0; index < IM_ARRAYSIZE(icons); ++index) {
        ImGui::PushID(index);
        ImGui::Button(icons[index], ImVec2(kIconButtonWidth, kIconButtonHeight));
        ImGui::PopID();
        if ((index + 1) % columns != 0 && index + 1 < IM_ARRAYSIZE(icons)) {
            ImGui::SameLine();
        }
    }
    ImGui::EndChild();

    SectionLabel("Recent");
    DisabledRow("Sample Component");
    SectionLabel("Favorites");
    DisabledRow("Empty");
    (void)state;
    PanelEnd();
}

void DrawArtboardGrid(ImDrawList& drawList, ImVec2 min, ImVec2 max, float step, ImU32 color) {
    for (float x = min.x; x <= max.x; x += step) {
        drawList.AddLine(ImVec2(x, min.y), ImVec2(x, max.y), color);
    }
    for (float y = min.y; y <= max.y; y += step) {
        drawList.AddLine(ImVec2(min.x, y), ImVec2(max.x, y), color);
    }
}

void DrawTargetPreview(ImDrawList& drawList, ImVec2 artboardMin, ImVec2 artboardSize,
                       UiToolShellReferenceAppState& state) {
    const ImVec2 buttonSize(160.0F, 40.0F);
    const ImVec2 buttonMin(artboardMin.x + artboardSize.x * 0.5F - buttonSize.x * 0.5F,
                           artboardMin.y + artboardSize.y * 0.5F - buttonSize.y * 0.5F);
    const ImVec2 buttonMax(buttonMin.x + buttonSize.x, buttonMin.y + buttonSize.y);
    drawList.AddRectFilled(buttonMin, buttonMax, IM_COL32(24, 26, 30, 255), 3.0F);
    drawList.AddRect(buttonMin, buttonMax, IM_COL32(72, 78, 88, 255), 3.0F, 0, 1.0F);
    const char* label = "Save File";
    const ImVec2 textSize = ImGui::CalcTextSize(label);
    drawList.AddText(ImVec2(buttonMin.x + (buttonSize.x - textSize.x) * 0.5F,
                            buttonMin.y + (buttonSize.y - textSize.y) * 0.5F),
                     IM_COL32(230, 232, 235, 255), label);

    if (state.selection == UiToolShellReferenceSelectionKind::ContainerNode ||
        state.selection == UiToolShellReferenceSelectionKind::LabelNode ||
        state.selection == UiToolShellReferenceSelectionKind::IconNode) {
        drawList.AddRect(ImVec2(buttonMin.x - 6.0F, buttonMin.y - 6.0F),
                         ImVec2(buttonMax.x + 6.0F, buttonMax.y + 6.0F), ShellColor::Accent, 0.0F,
                         0, 2.0F);
        drawList.AddRectFilled(ImVec2(buttonMin.x - 8.0F, buttonMin.y - 8.0F),
                               ImVec2(buttonMin.x - 2.0F, buttonMin.y - 2.0F), ShellColor::Accent);
        drawList.AddRectFilled(ImVec2(buttonMax.x + 2.0F, buttonMin.y - 8.0F),
                               ImVec2(buttonMax.x + 8.0F, buttonMin.y - 2.0F), ShellColor::Accent);
        drawList.AddRectFilled(ImVec2(buttonMin.x - 8.0F, buttonMax.y + 2.0F),
                               ImVec2(buttonMin.x - 2.0F, buttonMax.y + 8.0F), ShellColor::Accent);
        drawList.AddRectFilled(ImVec2(buttonMax.x + 2.0F, buttonMax.y + 2.0F),
                               ImVec2(buttonMax.x + 8.0F, buttonMax.y + 8.0F), ShellColor::Accent);
    }
}

void DrawCanvas(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("CANVAS", size);
    constexpr float kCanvasToolbarHeight = 88.0F;
    ImGui::BeginChild("CANVAS TOOLBAR", ImVec2(0.0F, kCanvasToolbarHeight), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::AlignTextToFramePadding();
    TextColoredU32(ShellColor::TextSecondary, "CANVAS TOOLBAR");
    ImGui::SameLine(160.0F);
    if (ImGui::Button("-", ImVec2(28.0F, 28.0F))) {
        state.canvas.zoom = std::max(0.25F, state.canvas.zoom - 0.10F);
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%.0f%%", state.canvas.zoom * 100.0F);
    ImGui::SameLine();
    if (ImGui::Button("+", ImVec2(28.0F, 28.0F))) {
        state.canvas.zoom = std::min(2.0F, state.canvas.zoom + 0.10F);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset", ImVec2(64.0F, 28.0F))) {
        state.canvas.zoom = 1.0F;
        state.canvas.panX = 0.0F;
        state.canvas.panY = 0.0F;
    }

    ImGui::SameLine();
    const char* states[] = {"Idle", "Hover", "Pressed", "Disabled", "Selected", "Focused"};
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Preview State:");
    for (int i = 0; i < IM_ARRAYSIZE(states); ++i) {
        ImGui::SameLine();
        ImGui::PushID(i);
        ImGui::InvisibleButton("##previewState", ImVec2(72.0F, 28.0F));
        if (ImGui::IsItemClicked()) {
            state.canvas.forcedPreviewState = i;
        }
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        if (state.canvas.forcedPreviewState == i) {
            ImGui::GetWindowDrawList()->AddRectFilled(min, max, ShellColor::AccentSubtle, 4.0F);
            ImGui::GetWindowDrawList()->AddRect(min, max, ShellColor::Accent, 4.0F, 0, 1.5F);
        }
        const ImVec2 textSize = ImGui::CalcTextSize(states[i]);
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(min.x + (72.0F - textSize.x) * 0.5F, min.y + (28.0F - textSize.y) * 0.5F),
            ShellColor::TextPrimary, states[i]);
        ImGui::PopID();
    }
    const char* viewports[] = {"1080p", "1440p", "4K", "ultrawide", "narrow dock"};
    const char* dpi[] = {"100%", "125%", "150%", "200%"};
    ImGui::SetNextItemWidth(112.0F);
    ImGui::Combo("Viewport", &state.canvas.viewportPreset, viewports, IM_ARRAYSIZE(viewports));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(96.0F);
    ImGui::Combo("DPI", &state.canvas.dpiPreset, dpi, IM_ARRAYSIZE(dpi));
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &state.canvas.showGrid);
    ImGui::SameLine();
    ImGui::Checkbox("Rulers", &state.canvas.showRulers);
    ImGui::EndChild();

    const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    const ImVec2 canvasSize = ImGui::GetContentRegionAvail();
    const ImVec2 canvasMax(canvasMin.x + canvasSize.x, canvasMin.y + canvasSize.y);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(canvasMin, canvasMax, ShellColor::PanelInset);
    drawList->PushClipRect(canvasMin, canvasMax, true);
    if (state.canvas.showGrid) {
        DrawArtboardGrid(*drawList, canvasMin, canvasMax, 24.0F, IM_COL32(38, 41, 47, 160));
    }

    const float baseScale = std::min((canvasSize.x - 96.0F) / state.canvas.artboardWidth,
                                     (canvasSize.y - 96.0F) / state.canvas.artboardHeight);
    const float scale = std::max(0.10F, baseScale * state.canvas.zoom);
    const ImVec2 artboardSize(state.canvas.artboardWidth * scale,
                              state.canvas.artboardHeight * scale);
    const ImVec2 artboardMin(canvasMin.x + (canvasSize.x - artboardSize.x) * 0.5F,
                             canvasMin.y + (canvasSize.y - artboardSize.y) * 0.5F);
    const ImVec2 artboardMax(artboardMin.x + artboardSize.x, artboardMin.y + artboardSize.y);

    drawList->AddRectFilled(artboardMin, artboardMax, IM_COL32(246, 247, 249, 255), 0.0F);
    drawList->AddRect(artboardMin, artboardMax, ShellColor::BorderStrong, 0.0F, 0, 1.0F);
    const char* artboardLabel = "artboard 1440 x 900";
    drawList->AddText(ImVec2(artboardMin.x + 12.0F, artboardMin.y - 22.0F),
                      ShellColor::TextSecondary, artboardLabel);
    DrawTargetPreview(*drawList, artboardMin, artboardSize, state);
    drawList->PopClipRect();

    ImGui::Dummy(canvasSize);
    PanelEnd();
}

void DrawInspectorRoot(UiToolShellReferenceAppState& state) {
    static std::array<char, 128> name{"Button Component"};
    static std::array<char, 128> description{};
    static std::array<char, 64> category{"Component"};
    static std::array<char, 96> tags{"button, chrome"};
    static std::array<char, 64> owner{"ui-tooling"};
    static std::array<char, 256> reviewNotes{"Visual reference only"};
    static int publishIndex = 0;

    if (ImGui::CollapsingHeader("Identity", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawFullWidthInput("Name", name.data(), name.size());
        DrawFullWidthInput("Description", description.data(), description.size());
        DrawFullWidthInput("Category", category.data(), category.size());
        DrawFullWidthInput("Tags", tags.data(), tags.size());
        DrawWrappedReadOnly("AssetId", "reference-only");
    }
    if (ImGui::CollapsingHeader("Variants", ImGuiTreeNodeFlags_DefaultOpen)) {
        SelectableRow("Primary", true);
        DisabledRow("Secondary");
        DisabledRow("Danger");
        DisabledRow("Ghost");
    }
    if (ImGui::CollapsingHeader("Properties", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawWrappedReadOnly("label", "text");
        DrawWrappedReadOnly("hasIcon", "bool");
        DrawWrappedReadOnly("variant", "enum");
    }
    if (ImGui::CollapsingHeader("Publish", ImGuiTreeNodeFlags_DefaultOpen)) {
        constexpr const char* kPublishStates[] = {"Draft", "Approved", "Deprecated"};
        DrawFullWidthCombo("Publish State", &publishIndex, kPublishStates,
                           IM_ARRAYSIZE(kPublishStates));
        DrawFullWidthInput("Owner", owner.data(), owner.size());
        DrawFullWidthMultilineInput("Review Notes", reviewNotes.data(), reviewNotes.size(), 72.0F);
    }
    (void)state;
}

void DrawInspectorContainer() {
    if (ImGui::CollapsingHeader("Layout", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextUnformatted("Size behavior: hug / fill / fixed");
        ImGui::TextUnformatted("Min width / Min height");
        ImGui::TextUnformatted("Padding / Align / Gap");
    }
    if (ImGui::CollapsingHeader("Appearance", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextUnformatted("Background token");
        ImGui::TextUnformatted("Border token");
        ImGui::TextUnformatted("Radius token");
        ImGui::TextUnformatted("Shadow token");
    }
    if (ImGui::CollapsingHeader("Effects", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextUnformatted("Blur / Noise / Gradient");
    }
}

void DrawInspectorLabel() {
    if (ImGui::CollapsingHeader("Content", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawWrappedReadOnly("Text", "Text content / exposed property binding");
    }
    if (ImGui::CollapsingHeader("Typography", ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* typography[] = {"Body", "Label", "Button", "Heading"};
        static int selectedTypography = 2;
        DrawFullWidthCombo("Typography", &selectedTypography, typography, IM_ARRAYSIZE(typography));
    }
    if (ImGui::CollapsingHeader("Color", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawWrappedReadOnly("Text color", "Text color token");
    }
}

void DrawInspectorIcon() {
    if (ImGui::CollapsingHeader("Icon", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Button("Choose Icon", ImVec2(-1.0F, 28.0F));
        ImGui::TextDisabled("Current: folder-open");
        ImGui::TextUnformatted("Size");
        ImGui::TextUnformatted("Color token");
    }
}

void DrawInspector(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("INSPECTOR", size);
    switch (state.selection) {
    case UiToolShellReferenceSelectionKind::DocumentRoot:
        DrawInspectorRoot(state);
        break;
    case UiToolShellReferenceSelectionKind::ContainerNode:
        DrawInspectorContainer();
        break;
    case UiToolShellReferenceSelectionKind::LabelNode:
        DrawInspectorLabel();
        break;
    case UiToolShellReferenceSelectionKind::IconNode:
        DrawInspectorIcon();
        break;
    case UiToolShellReferenceSelectionKind::None:
        TextColoredU32(ShellColor::TextMuted, "No selection");
        break;
    }
    PanelEnd();
}

void DrawHierarchy(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("HIERARCHY", size);
    if (SelectableRow("Component Root      eye lock",
                      state.selection == UiToolShellReferenceSelectionKind::DocumentRoot)) {
        state.selection = UiToolShellReferenceSelectionKind::DocumentRoot;
    }
    ImGui::Indent(16.0F);
    if (SelectableRow("Container           eye lock",
                      state.selection == UiToolShellReferenceSelectionKind::ContainerNode)) {
        state.selection = UiToolShellReferenceSelectionKind::ContainerNode;
    }
    ImGui::Indent(16.0F);
    if (SelectableRow("T Label             eye lock",
                      state.selection == UiToolShellReferenceSelectionKind::LabelNode)) {
        state.selection = UiToolShellReferenceSelectionKind::LabelNode;
    }
    if (SelectableRow("Icon                eye lock",
                      state.selection == UiToolShellReferenceSelectionKind::IconNode)) {
        state.selection = UiToolShellReferenceSelectionKind::IconNode;
    }
    ImGui::Unindent(32.0F);
    PanelEnd();
}

void DrawStateMatrix(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("STATE MATRIX", size);
    constexpr const char* kVariants[] = {"Primary", "Secondary", "Danger", "Ghost"};
    constexpr const char* kStates[] = {"Idle",     "Hover",    "Pressed",
                                       "Disabled", "Selected", "Focused"};
    static int selectedVariant = 0;
    static int selectedState = 0;
    if (ImGui::BeginTable("StateMatrixGrid", 7, ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("");
        for (const char* stateLabel : kStates) {
            ImGui::TableSetupColumn(stateLabel);
        }
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers, 24.0F);
        ImGui::TableSetColumnIndex(0);
        ImGui::Dummy(ImVec2(0.0F, 20.0F));
        for (int col = 0; col < IM_ARRAYSIZE(kStates); ++col) {
            ImGui::TableSetColumnIndex(col + 1);
            const float columnWidth = ImGui::GetContentRegionAvail().x;
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            const ImVec2 textSize = ImGui::CalcTextSize(kStates[col]);
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(cursor.x + (columnWidth - textSize.x) * 0.5F, cursor.y + 2.0F),
                ShellColor::TextPrimary, kStates[col]);
            ImGui::Dummy(ImVec2(columnWidth, 20.0F));
        }
        for (int row = 0; row < IM_ARRAYSIZE(kVariants); ++row) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0F);
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(kVariants[row]);
            for (int col = 0; col < IM_ARRAYSIZE(kStates); ++col) {
                ImGui::TableSetColumnIndex(col + 1);
                const bool defined = row == 0 || col == 0 || col == 3;
                ImGui::PushID(row * 16 + col);
                const float columnWidth = ImGui::GetContentRegionAvail().x;
                ImGui::InvisibleButton("##cell", ImVec2(columnWidth, 20.0F));
                if (ImGui::IsItemClicked()) {
                    selectedVariant = row;
                    selectedState = col;
                }
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                const float pillWidth = std::clamp(columnWidth * 0.42F, 72.0F, 112.0F);
                const float pillMinX = min.x + (columnWidth - pillWidth) * 0.5F;
                const ImVec2 fillMin(pillMinX, min.y + 1.0F);
                const ImVec2 fillMax(pillMinX + pillWidth, max.y - 1.0F);
                const bool selected = selectedVariant == row && selectedState == col;
                if (defined) {
                    ImGui::GetWindowDrawList()->AddRectFilled(fillMin, fillMax,
                                                              ShellColor::AccentSubtle, 4.0F);
                }
                if (selected) {
                    ImGui::GetWindowDrawList()->AddRect(fillMin, fillMax, ShellColor::Accent, 4.0F,
                                                        0, 1.5F);
                }
                const char* label = defined ? "filled" : "missing";
                const ImVec2 textSize = ImGui::CalcTextSize(label);
                const float textAreaWidth = defined ? pillWidth : columnWidth;
                const float textMinX = defined ? fillMin.x : min.x;
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(textMinX + (textAreaWidth - textSize.x) * 0.5F, min.y + 2.0F),
                    ShellColor::TextPrimary, label);
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    TextColoredU32(ShellColor::TextSecondary, "filled = defined    missing = missing / undefined");
    (void)state;
    PanelEnd();
}

void DrawDiagnostics(UiToolShellReferenceAppState& state, ImVec2 size) {
    PanelBegin("DIAGNOSTICS", size);
    ImGui::Button("All", ImVec2(52.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Errors", ImVec2(72.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Warnings", ImVec2(92.0F, 28.0F));
    ImGui::SameLine();
    ImGui::Button("Info", ImVec2(56.0F, 28.0F));
    ImGui::Separator();

    TextColoredU32(ShellColor::Success, "No asset issues.");
    if (!state.runtimeDiagnostic.empty()) {
        TextColoredU32(ShellColor::Warning, state.runtimeDiagnostic.c_str());
    }
    if (!state.dguiDiagnostic.empty()) {
        TextColoredU32(ShellColor::Warning, state.dguiDiagnostic.c_str());
    }
    TextColoredU32(ShellColor::TextMuted, "Visual reference only. No document validation.");
    PanelEnd();
}

void DrawStatusBar(UiToolShellReferenceAppState& state) {
    ImGui::BeginChild("STATUS BAR", ImVec2(0.0F, 24.0F), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetCursorPos(ImVec2(12.0F, 4.0F));
    TextColoredU32(ShellColor::Success, "Visual Only");
    ImGui::SameLine();
    TextColoredU32(ShellColor::TextSecondary, "Workbench Shell Reference");
    SameLineSeparator();
    ImGui::TextUnformatted("Tool: Select");
    SameLineSeparator();
    const float dpiScale = state.canvas.dpiPreset == 0   ? 1.0F
                           : state.canvas.dpiPreset == 1 ? 1.25F
                           : state.canvas.dpiPreset == 2 ? 1.5F
                                                         : 2.0F;
    ImGui::Text("DPI %.2f", dpiScale);
    (void)state;
    ImGui::EndChild();
}

void DrawVerticalSplitter(const char* id, float height, float* targetWidth, float minWidth,
                          float maxWidth, bool growsWithPositiveDrag) {
    ImGui::PushID(id);
    ImGui::InvisibleButton("##splitter", ImVec2(8.0F, height));
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImU32 color = (active || hovered) ? ShellColor::Accent : ShellColor::BorderStrong;
    const float x = (min.x + max.x) * 0.5F;
    drawList->AddRectFilled(ImVec2(x - 1.0F, min.y), ImVec2(x + 1.0F, max.y), color);
    if (active) {
        const float delta = ImGui::GetIO().MouseDelta.x;
        const float signedDelta = growsWithPositiveDrag ? delta : -delta;
        *targetWidth = std::clamp(*targetWidth + signedDelta, minWidth, maxWidth);
    }
    ImGui::PopID();
}

void DrawHorizontalSplitter(const char* id, float width, float* targetHeight, float minHeight,
                            float maxHeight) {
    ImGui::PushID(id);
    ImGui::InvisibleButton("##splitter", ImVec2(width, 8.0F));
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImU32 color = (active || hovered) ? ShellColor::Accent : ShellColor::BorderStrong;
    const float y = (min.y + max.y) * 0.5F;
    drawList->AddRectFilled(ImVec2(min.x, y - 1.0F), ImVec2(max.x, y + 1.0F), color);
    if (active) {
        *targetHeight =
            std::clamp(*targetHeight - ImGui::GetIO().MouseDelta.y, minHeight, maxHeight);
    }
    ImGui::PopID();
}

void DrawReferenceShell(UiToolShellReferenceAppState& state) {
    ApplyShellStyle();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->WorkSize, ImGuiCond_Always);
    ImGui::SetNextWindowViewport(viewport->ID);

    constexpr ImGuiWindowFlags kRootFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::Begin("UI Tool Shell Reference", nullptr, kRootFlags);
    ImGui::GetWindowDrawList()->AddRectFilled(viewport->WorkPos,
                                              ImVec2(viewport->WorkPos.x + viewport->WorkSize.x,
                                                     viewport->WorkPos.y + viewport->WorkSize.y),
                                              ShellColor::AppBg);
    DrawMenuBar();
    DrawToolBar(state);

    constexpr float kWorkspaceGutter = 12.0F;
    constexpr float kLeftRailDefaultWidth = 300.0F;
    constexpr float kLeftRailMaxWidth = 420.0F;
    constexpr float kRightRailDefaultWidth = 360.0F;
    constexpr float kRightRailMaxWidth = 520.0F;
    constexpr float kMinCenterWidth = 720.0F;
    constexpr float kSplitterThickness = 8.0F;
    static float leftRailWidth = kLeftRailDefaultWidth;
    static float rightRailWidth = kRightRailDefaultWidth;
    static float bottomAreaHeight = 0.0F;

    const float statusBarHeight = 24.0F;
    const float availableHeight =
        ImGui::GetContentRegionAvail().y - statusBarHeight - 4.0F - kWorkspaceGutter;
    const float defaultBottomHeight = std::min(240.0F, std::max(160.0F, availableHeight * 0.24F));
    const float maxBottomHeight = std::max(defaultBottomHeight, availableHeight * 0.5F);
    if (bottomAreaHeight <= 0.0F) {
        bottomAreaHeight = defaultBottomHeight;
    }
    bottomAreaHeight = std::clamp(bottomAreaHeight, defaultBottomHeight, maxBottomHeight);
    const float centerHeight =
        std::max(320.0F, availableHeight - bottomAreaHeight - kSplitterThickness);

    const float workspaceWidth = ImGui::GetContentRegionAvail().x - kWorkspaceGutter;
    const float maxLeftByCenter =
        workspaceWidth - rightRailWidth - kMinCenterWidth - kSplitterThickness * 2.0F;
    const float leftRailAllowedMax =
        std::max(kLeftRailDefaultWidth, std::min(kLeftRailMaxWidth, maxLeftByCenter));
    leftRailWidth = std::clamp(leftRailWidth, kLeftRailDefaultWidth, leftRailAllowedMax);
    const float maxRightByCenter =
        workspaceWidth - leftRailWidth - kMinCenterWidth - kSplitterThickness * 2.0F;
    const float rightRailAllowedMax =
        std::max(kRightRailDefaultWidth, std::min(kRightRailMaxWidth, maxRightByCenter));
    rightRailWidth = std::clamp(rightRailWidth, kRightRailDefaultWidth, rightRailAllowedMax);
    const float centerWidth =
        std::max(kMinCenterWidth,
                 workspaceWidth - leftRailWidth - rightRailWidth - kSplitterThickness * 2.0F);

    ImGui::SetCursorPosX(kWorkspaceGutter);
    ImGui::BeginChild("ReferenceShellMainArea", ImVec2(-kWorkspaceGutter, centerHeight), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DrawLibrary(state, ImVec2(leftRailWidth, centerHeight));
    ImGui::SameLine(0.0F, 0.0F);
    DrawVerticalSplitter("LeftRailSplitter", centerHeight, &leftRailWidth, kLeftRailDefaultWidth,
                         leftRailAllowedMax, true);
    ImGui::SameLine(0.0F, 0.0F);
    DrawCanvas(state, ImVec2(centerWidth, centerHeight));
    ImGui::SameLine(0.0F, 0.0F);
    DrawVerticalSplitter("RightRailSplitter", centerHeight, &rightRailWidth, kRightRailDefaultWidth,
                         rightRailAllowedMax, false);
    ImGui::SameLine(0.0F, 0.0F);
    DrawInspector(state, ImVec2(rightRailWidth, centerHeight));
    ImGui::EndChild();

    ImGui::SetCursorPosX(kWorkspaceGutter);
    DrawHorizontalSplitter("BottomAreaSplitter", workspaceWidth, &bottomAreaHeight,
                           defaultBottomHeight, maxBottomHeight);

    ImGui::SetCursorPosX(kWorkspaceGutter);
    ImGui::BeginChild("ReferenceShellBottomArea", ImVec2(-kWorkspaceGutter, bottomAreaHeight),
                      false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DrawHierarchy(state, ImVec2(leftRailWidth, bottomAreaHeight));
    ImGui::SameLine(0.0F, 0.0F);
    DrawVerticalSplitter("BottomLeftRailSplitter", bottomAreaHeight, &leftRailWidth,
                         kLeftRailDefaultWidth, leftRailAllowedMax, true);
    ImGui::SameLine(0.0F, 0.0F);
    DrawStateMatrix(state, ImVec2(centerWidth, bottomAreaHeight));
    ImGui::SameLine(0.0F, 0.0F);
    DrawVerticalSplitter("BottomRightRailSplitter", bottomAreaHeight, &rightRailWidth,
                         kRightRailDefaultWidth, rightRailAllowedMax, false);
    ImGui::SameLine(0.0F, 0.0F);
    DrawDiagnostics(state, ImVec2(rightRailWidth, bottomAreaHeight));
    ImGui::EndChild();

    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - statusBarHeight);
    DrawStatusBar(state);
    ImGui::End();
}

class FrameScope {
  public:
    FrameScope(UiToolShellReferenceRuntimeHost& runtime, app::EngineContext& engine) noexcept
        : runtime_(runtime), engine_(engine) {}

    FrameScope(const FrameScope&) = delete;
    auto operator=(const FrameScope&) -> FrameScope& = delete;

    ~FrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = runtime_.EndFrame(engine_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory,
                          "UI Tool Shell Reference ImGui frame auto-close failed: %s",
                          std::string(result.GetMessage()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return runtime_.EndFrame(engine_);
    }

  private:
    UiToolShellReferenceRuntimeHost& runtime_;
    app::EngineContext& engine_;
    bool active_ = true;
};

} // namespace

struct UiToolShellReferenceRenderPath::Impl {
    UiToolShellReferenceRuntimeHost runtime;
    UiToolShellReferenceAppState state;
    bool requestedDefaultMaximize = false;

    [[nodiscard]] auto EnsureDefaultMaximized(app::EngineContext& engine) -> Result<void> {
        if (requestedDefaultMaximize) {
            return Result<void>::Ok();
        }
        requestedDefaultMaximize = true;
        if (engine.window == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UI Tool Shell Reference requires a Window for default maximize");
        }
        auto placement = engine.window->GetPlacement();
        if (placement.IsErr()) {
            return Result<void>::Err(placement.GetError(),
                                     "UI Tool Shell Reference default maximize: " +
                                         std::string(placement.GetMessage()));
        }
        auto target = placement.Unwrap();
        if (target.maximized) {
            return Result<void>::Ok();
        }
        target.maximized = true;
        auto applied = engine.window->SetPlacement(target);
        if (applied.IsErr()) {
            return Result<void>::Err(applied.GetError(),
                                     "UI Tool Shell Reference default maximize: " +
                                         std::string(applied.GetMessage()));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        auto maximize = EnsureDefaultMaximized(engine);
        if (maximize.IsErr()) {
            state.runtimeDiagnostic = std::string(maximize.GetMessage());
            return maximize;
        }
        auto init = runtime.EnsureInitialized(engine, state.runtimeDiagnostic);
        if (init.IsErr()) {
            return init;
        }
        return Result<void>::Ok();
    }
};

UiToolShellReferenceRenderPath::UiToolShellReferenceRenderPath() noexcept = default;
UiToolShellReferenceRenderPath::~UiToolShellReferenceRenderPath() = default;

auto UiToolShellReferenceRenderPath::Create(app::EngineContext& context,
                                            const std::string& shaderDir)
    -> Result<std::unique_ptr<UiToolShellReferenceRenderPath>> {
    auto validate = ValidateContext(context);
    if (validate.IsErr()) {
        return Result<std::unique_ptr<UiToolShellReferenceRenderPath>>::Err(
            validate.GetError(), std::string(validate.GetMessage()));
    }
    auto path = std::make_unique<UiToolShellReferenceRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->runtime.SetShaderDir(shaderDir);
    return Result<std::unique_ptr<UiToolShellReferenceRenderPath>>::Ok(std::move(path));
}

auto UiToolShellReferenceRenderPath::Name() const noexcept -> std::string_view {
    return "ui_tool_shell_reference";
}

auto UiToolShellReferenceRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto init = impl_->EnsureInitialized(engine);
    if (init.IsErr()) {
        return init;
    }
    auto begin = impl_->runtime.BeginFrame(engine);
    if (begin.IsErr()) {
        return begin;
    }
    FrameScope frame{impl_->runtime, engine};

    auto drawContext = impl_->runtime.CreateDrawContext();
    if (drawContext.IsErr()) {
        return Result<void>::Err(drawContext.GetError(),
                                 "UI Tool Shell Reference draw context: " +
                                     std::string(drawContext.GetMessage()));
    }
    DrawReferenceShell(impl_->state);

    auto end = frame.End();
    if (end.IsErr()) {
        return end;
    }
    return Result<void>::Ok();
}

auto UiToolShellReferenceRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Tool Shell Reference requires an RHI device");
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UI Tool Shell Reference requires a render frame resource context");
    }
    if (context.renderFrameResource->framesInFlight !=
        UiToolShellReferenceRuntimeHost::kFramesInFlight) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Tool Shell Reference render frame resource "
                                 "framesInFlight does not match ImGui setup");
    }
    auto swapchainResult = context.engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "UI Tool Shell Reference swapchain declaration failed: " +
                                     std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = swapchain.GetWidth(),
                         .height = swapchain.GetHeight(),
                         .format = swapchain.GetFormat(),
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;

    auto passResult = builder.BeginPass(
        "ui_tool_shell_reference_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "UI Tool Shell Reference swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.047F, 0.051F, 0.059F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }
            auto renderResult = impl_->runtime.Render(ctx.commandList, renderFrameSlot);
            if (renderResult.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }
            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void UiToolShellReferenceRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                          std::uint32_t) {}

void UiToolShellReferenceRenderPath::Shutdown(app::EngineContext&) {
    impl_->runtime.Shutdown();
    DUCT_LOG_INFO(kLogCategory, "UI Tool Shell Reference render path shut down");
}

auto UiToolShellReferenceRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->runtime.IsInitialized()) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto process = impl_->runtime.ProcessEvent(event);
    if (process.IsErr()) {
        return Result<ER>::Err(process.GetError(), std::string(process.GetMessage()));
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->runtime.WantCaptureMouse() || impl_->runtime.WantCaptureKeyboard()) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::ui_tool_shell_reference
