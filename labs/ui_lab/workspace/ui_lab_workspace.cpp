#include "labs/ui_lab/workspace/ui_lab_workspace.h"

#include "labs/ui_lab/surfaces/editor_shell_lab_host.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

struct PageWindowPlacement {
    ImVec2 pos;
    ImVec2 size;
};

void ApplyPagePlacement(const UiLabAppState& state, const PageWindowPlacement& placement) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(placement.pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(placement.size, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(placement.size, ImGuiCond_FirstUseEver);
}

[[nodiscard]] auto
DrawPageWindow(UiLabAppState& state, bool& open, const char* title,
               const PageWindowPlacement& placement, const ui_runtime::UiDrawContext& ui,
               const dgui::DguiContext* dgui, const UiLabWorkspaceSurfaces& surfaces,
               UiLabWorkspaceSurfaceFn surface, UiLabWorkspaceSurfaceFn fallback) -> Result<void> {
    if (!open) {
        return Result<void>::Ok();
    }

    ApplyPagePlacement(state, placement);
    if (!ImGui::Begin(title, &open)) {
        ImGui::End();
        return Result<void>::Ok();
    }

    UiLabWorkspaceSurfaceContext context{
        .workspace = state.workspace,
        .ui = ui,
        .dgui = dgui,
        .viewportSlot = surfaces.viewportSlot,
    };

    auto result = (surface != nullptr ? surface : fallback)(context);
    if (result.IsErr()) {
        state.workspace.diagnostic = std::string(result.GetMessage());
        ImGui::TextWrapped("%s", state.workspace.diagnostic.c_str());
        ImGui::End();
        return result;
    }

    ImGui::End();
    return Result<void>::Ok();
}

} // namespace

auto DrawUiLabProjectManagerPage(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                 const dgui::DguiContext* dgui,
                                 const UiLabWorkspaceSurfaces& surfaces) -> Result<void> {
    return DrawPageWindow(
        state, state.windows.projectManagerPage, "Project Manager Page",
        PageWindowPlacement{.pos = ImVec2{340.0F, 16.0F}, .size = ImVec2{760.0F, 560.0F}}, ui, dgui,
        surfaces, surfaces.managerSurface, DrawDefaultManagerWorkspaceSurface);
}

auto DrawUiLabEditorWorkspacePage(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                  const dgui::DguiContext* dgui,
                                  const UiLabWorkspaceSurfaces& surfaces) -> Result<void> {
    (void)dgui;
    (void)surfaces;
    if (!state.windows.editorWorkspacePage) {
        return Result<void>::Ok();
    }
    // The Editor Workspace Page drives the real EditorShell, which creates its
    // own full-viewport "Workspace###duct.editor.workspace" window. It cannot
    // be nested inside a Lab page window, so this page bypasses DrawPageWindow
    // and delegates directly to the EditorShellLabHost.
    if (state.editorShellHost == nullptr) {
        state.workspace.diagnostic =
            "EditorShellLabHost is not initialized (theme store unavailable).";
        return Result<void>::Ok();
    }
    return state.editorShellHost->Draw(state.workspace, ui);
}

auto DrawUiLabWindowChromePage(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                               const dgui::DguiContext* dgui,
                               const UiLabWorkspaceSurfaces& surfaces) -> Result<void> {
    return DrawPageWindow(
        state, state.windows.windowChromePage, "Window Chrome Page",
        PageWindowPlacement{.pos = ImVec2{1116.0F, 16.0F}, .size = ImVec2{440.0F, 520.0F}}, ui,
        dgui, surfaces, surfaces.chromeSurface, DrawDefaultChromeWorkspaceSurface);
}

} // namespace duct::ui_lab
