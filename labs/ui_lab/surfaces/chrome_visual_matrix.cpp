#include "labs/ui_lab/surfaces/chrome_visual_matrix.h"

#include <imgui.h>

#include <array>
#include <cstddef>

namespace duct::ui_lab {

namespace {

void RecordVisualButton(UiLabWorkspaceState& workspace, const char* action) {
    if (ImGui::Button(action)) {
        workspace.actions.Record("chrome.visual", action, "visual-only mock window command");
    }
}

} // namespace

auto DrawChromeVisualMatrix(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Window Chrome Visual Matrix");
    ImGui::TextUnformatted("Visual-only draw-list fixture");
    ImGui::Text("Preview mode: %s",
                workspace.fixture.customChrome ? "Custom editor chrome" : "Native decorated");
    if (workspace.fixture.dpiChromeRestartRequired) {
        ImGui::TextWrapped("%s", workspace.fixture.diagnostic.c_str());
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 112.0F};
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(origin, ImVec2{origin.x + size.x, origin.y + size.y},
                            IM_COL32(22, 25, 30, 255), 4.0F);
    drawList->AddRectFilled(origin, ImVec2{origin.x + size.x, origin.y + 30.0F},
                            IM_COL32(38, 43, 50, 255), 4.0F);
    drawList->AddText(ImVec2{origin.x + 10.0F, origin.y + 8.0F}, IM_COL32(210, 218, 230, 255),
                      "visual caption region");
    const float buttonY = origin.y + 4.0F;
    const std::array<const char*, 3> buttons{{"_", "[]", "x"}};
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const float x = origin.x + size.x - 116.0F + (static_cast<float>(i) * 38.0F);
        drawList->AddRectFilled(ImVec2{x, buttonY}, ImVec2{x + 34.0F, buttonY + 22.0F},
                                IM_COL32(53, 60, 70, 255), 3.0F);
        drawList->AddText(ImVec2{x + 10.0F, buttonY + 4.0F}, IM_COL32(230, 235, 242, 255),
                          buttons[i]);
    }
    ImGui::Dummy(size);

    RecordVisualButton(workspace, "Minimize");
    ImGui::SameLine();
    RecordVisualButton(workspace, "Maximize");
    ImGui::SameLine();
    RecordVisualButton(workspace, "Close");

    const char* checklistLabels[] = {
        "visual titlebar proportions match product shell",
        "visual rounded corner treatment is present",
        "visual caption region is distinguishable",
        "visual resize/caption annotations are readable",
        "visual min/max/close buttons are aligned",
        "visual DPI/restart warning is visible",
        "native behavior must be verified in native_chrome_lab",
    };
    for (std::size_t i = 0; i < workspace.manualGate.checklist.size(); ++i) {
        ImGui::Checkbox(checklistLabels[i], &workspace.manualGate.checklist[i]);
    }
    ImGui::InputTextMultiline("Visual matrix notes", workspace.manualGate.notes.data(),
                              workspace.manualGate.notes.size(), ImVec2{-1.0F, 54.0F});
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
