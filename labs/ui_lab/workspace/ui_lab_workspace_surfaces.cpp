#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"

#include "engine/ui/dgui/dgui_draw.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <string>

namespace duct::ui_lab {

namespace {

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& size) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size.x, .y = min.y + size.y},
    };
}

void RecordButton(UiLabWorkspaceState& workspace, const char* surface, const char* action,
                  const char* detail = "") {
    if (ImGui::Button(action)) {
        workspace.actions.Record(surface, action, detail);
    }
}

void DrawFixtureSummary(const UiLabWorkspaceFixture& fixture) {
    ImGui::Text("Project: %s", fixture.hasProject ? fixture.projectName.c_str() : "<none>");
    ImGui::Text("Scene: %s", fixture.sceneName.c_str());
    ImGui::Text("Dirty: %s", fixture.documentDirty ? "yes" : "no");
    ImGui::Text("Save As: %s", fixture.saveAsRequired ? "required" : "not required");
}

} // namespace

auto DrawDefaultLauncherWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Project Launcher Experiment");
    ImGui::Columns(3, "launcher_columns", false);
    ImGui::TextUnformatted("Create");
    ImGui::TextWrapped("New project path fixture");
    RecordButton(workspace, "launcher", "Create", "mock create project");
    ImGui::NextColumn();
    ImGui::TextUnformatted("Open");
    ImGui::TextWrapped("Native folder dialog fixture");
    RecordButton(workspace, "launcher", "Browse", "mock folder dialog");
    ImGui::SameLine();
    RecordButton(workspace, "launcher", "Open", "mock open project");
    ImGui::NextColumn();
    ImGui::TextUnformatted("Recent");
    ImGui::TextWrapped("%s", workspace.fixture.projectName.c_str());
    RecordButton(workspace, "launcher", "Pin Recent", workspace.fixture.projectName.c_str());
    ImGui::Columns(1);
    return Result<void>::Ok();
}

auto DrawDefaultWorkspaceViewportSlot(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    const auto& fixture = context.workspace.fixture;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 180.0F};
    ImGui::Dummy(size);
    if (context.dgui != nullptr) {
        const dgui::DguiRect rect = ToRect(pos, size);
        auto surface =
            dgui::DrawSurface(*context.dgui, dgui::DguiSurfaceDesc{
                                                 .rect = rect,
                                                 .surface = dgui::DguiSurfaceRole::AppBg,
                                                 .stroke = dgui::DguiStrokeRole::Accent,
                                                 .radius = context.dgui->style.metrics.radiusSm,
                                             });
        if (surface.IsErr()) {
            return surface;
        }
        const char* label = fixture.viewportTextureAvailable ? "Viewport texture fixture"
                                                             : "Missing viewport texture fixture";
        auto text = dgui::DrawTextClipped(*context.dgui, rect, dgui::DguiTextRole::Muted, label,
                                          dgui::DguiTextAlign::Center);
        if (text.IsErr()) {
            return text;
        }
    } else {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(pos, ImVec2{pos.x + size.x, pos.y + size.y},
                                IM_COL32(12, 14, 18, 255), 3.0F);
    }
    return Result<void>::Ok();
}

auto DrawDefaultEditorWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Editor Workspace Experiment");
    DrawFixtureSummary(workspace.fixture);
    if (workspace.fixture.blockingDiagnostic) {
        ImGui::TextWrapped("%s", workspace.fixture.diagnostic.c_str());
    }

    if (ImGui::Button("Save")) {
        workspace.actions.Record("editor", "Save", workspace.fixture.sceneName);
        if (workspace.fixture.saveAsRequired) {
            workspace.diagnostic = "Save requested; Save As is required by the fixture.";
        } else {
            workspace.fixture.documentDirty = false;
            workspace.diagnostic.clear();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Save As")) {
        workspace.actions.Record("editor", "Save As", workspace.fixture.sceneName);
        workspace.fixture.saveAsRequired = false;
        workspace.fixture.documentDirty = false;
        workspace.diagnostic.clear();
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
        workspace.actions.Record("editor", "Discard", workspace.fixture.sceneName);
        workspace.fixture.documentDirty = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel Close")) {
        workspace.actions.Record("editor", "Cancel Close", workspace.fixture.sceneName);
    }

    return (context.viewportSlot != nullptr ? context.viewportSlot
                                            : DrawDefaultWorkspaceViewportSlot)(context);
}

auto DrawDefaultChromeWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Window Chrome Experiment");
    ImGui::Text("Mode: %s",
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
                      "drag/caption region");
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

    RecordButton(workspace, "chrome", "Minimize", "mock window command");
    ImGui::SameLine();
    RecordButton(workspace, "chrome", "Maximize", "mock window command");
    ImGui::SameLine();
    RecordButton(workspace, "chrome", "Close", "mock dirty close request");

    const char* checklistLabels[] = {
        "DWM shadow visible",
        "rounded corners preserved",
        "snap/tile still opens",
        "caption drag works",
        "edge resize works",
        "min/max/close dispatches commands",
        "native dialog is window-modal",
    };
    for (std::size_t i = 0; i < workspace.manualGate.checklist.size(); ++i) {
        ImGui::Checkbox(checklistLabels[i], &workspace.manualGate.checklist[i]);
    }
    ImGui::InputTextMultiline("Manual gate notes", workspace.manualGate.notes.data(),
                              workspace.manualGate.notes.size(), ImVec2{-1.0F, 54.0F});
    return Result<void>::Ok();
}

auto DrawDefaultWorkspaceDiagnosticsSlot(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Action Recorder");
    if (ImGui::Button("Clear Actions")) {
        workspace.actions.Clear();
    }
    const auto& records = workspace.actions.Records();
    if (records.empty()) {
        ImGui::TextUnformatted("No actions recorded.");
        return Result<void>::Ok();
    }
    for (const UiLabRecordedAction& record : records) {
        ImGui::Text("#%llu %s.%s %s", static_cast<unsigned long long>(record.sequence),
                    record.surface.c_str(), record.action.c_str(), record.detail.c_str());
    }
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
