#include "labs/ui_lab/workspace/ui_lab_workspace.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{320.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{620.0F, 500.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{620.0F, 500.0F}, ImGuiCond_FirstUseEver);
}

void DrawModeSelector(UiLabWorkspaceState& workspace) {
    int mode = static_cast<int>(workspace.mode);
    const char* modes[] = {
        UiLabWorkspaceModeLabel(UiLabWorkspaceMode::ProjectLauncher),
        UiLabWorkspaceModeLabel(UiLabWorkspaceMode::EditorWorkspace),
        UiLabWorkspaceModeLabel(UiLabWorkspaceMode::WindowChrome),
    };
    if (ImGui::Combo("Workflow", &mode, modes, IM_ARRAYSIZE(modes))) {
        workspace.mode = static_cast<UiLabWorkspaceMode>(mode);
        workspace.actions.Record("workspace", "mode", UiLabWorkspaceModeLabel(workspace.mode));
    }

    int preset = static_cast<int>(workspace.preset);
    const char* presets[] = {
        UiLabFixturePresetLabel(UiLabFixturePreset::CleanProject),
        UiLabFixturePresetLabel(UiLabFixturePreset::DirtyScene),
        UiLabFixturePresetLabel(UiLabFixturePreset::SaveAsRequired),
        UiLabFixturePresetLabel(UiLabFixturePreset::BlockingDiagnostic),
        UiLabFixturePresetLabel(UiLabFixturePreset::DpiChromeRestart),
    };
    if (ImGui::Combo("Fixture", &preset, presets, IM_ARRAYSIZE(presets))) {
        ApplyUiLabWorkspacePreset(workspace, static_cast<UiLabFixturePreset>(preset));
    }
}

[[nodiscard]] auto DrawActiveSurface(UiLabWorkspaceSurfaceContext& context,
                                     const UiLabWorkspaceSurfaces& surfaces) -> Result<void> {
    switch (context.workspace.mode) {
    case UiLabWorkspaceMode::ProjectLauncher:
        return (surfaces.launcherSurface != nullptr ? surfaces.launcherSurface
                                                    : DrawDefaultLauncherWorkspaceSurface)(context);
    case UiLabWorkspaceMode::EditorWorkspace:
        return (surfaces.editorWorkspaceSurface != nullptr
                    ? surfaces.editorWorkspaceSurface
                    : DrawDefaultEditorWorkspaceSurface)(context);
    case UiLabWorkspaceMode::WindowChrome:
        return (surfaces.chromeSurface != nullptr ? surfaces.chromeSurface
                                                  : DrawDefaultChromeWorkspaceSurface)(context);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawUiLabWorkspace(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                        const dgui::DguiContext* dgui, const UiLabWorkspaceSurfaces& surfaces)
    -> Result<void> {
    if (!state.windows.workspace) {
        return Result<void>::Ok();
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("UI Lab Workspace", &state.windows.workspace)) {
        ImGui::End();
        return Result<void>::Ok();
    }

    state.workspace.diagnostic.clear();
    DrawModeSelector(state.workspace);
    UiLabWorkspaceSurfaceContext context{
        .workspace = state.workspace,
        .ui = ui,
        .dgui = dgui,
        .viewportSlot = surfaces.viewportSlot,
    };

    auto surface = DrawActiveSurface(context, surfaces);
    if (surface.IsErr()) {
        state.workspace.diagnostic = std::string(surface.GetMessage());
        ImGui::TextWrapped("%s", state.workspace.diagnostic.c_str());
        ImGui::End();
        return surface;
    }

    auto diagnostics =
        (surfaces.diagnosticsSlot != nullptr ? surfaces.diagnosticsSlot
                                             : DrawDefaultWorkspaceDiagnosticsSlot)(context);
    if (diagnostics.IsErr()) {
        state.workspace.diagnostic = std::string(diagnostics.GetMessage());
        ImGui::TextWrapped("%s", state.workspace.diagnostic.c_str());
        ImGui::End();
        return diagnostics;
    }

    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
