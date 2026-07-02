#include "labs/ui_lab/workspace/ui_lab_workspace_state.h"

namespace duct::ui_lab {

auto UiLabWorkspaceModeLabel(UiLabWorkspaceMode mode) noexcept -> const char* {
    switch (mode) {
    case UiLabWorkspaceMode::ProjectLauncher:
        return "Project Launcher";
    case UiLabWorkspaceMode::EditorWorkspace:
        return "Editor Workspace";
    case UiLabWorkspaceMode::WindowChrome:
        return "Window Chrome";
    }
    return "Project Launcher";
}

auto UiLabFixturePresetLabel(UiLabFixturePreset preset) noexcept -> const char* {
    switch (preset) {
    case UiLabFixturePreset::CleanProject:
        return "Clean project";
    case UiLabFixturePreset::DirtyScene:
        return "Dirty scene";
    case UiLabFixturePreset::SaveAsRequired:
        return "Save As required";
    case UiLabFixturePreset::BlockingDiagnostic:
        return "Blocking diagnostic";
    case UiLabFixturePreset::DpiChromeRestart:
        return "DPI/chrome restart";
    }
    return "Clean project";
}

auto BuildUiLabWorkspaceFixture(UiLabFixturePreset preset) -> UiLabWorkspaceFixture {
    UiLabWorkspaceFixture fixture;
    switch (preset) {
    case UiLabFixturePreset::CleanProject:
        break;
    case UiLabFixturePreset::DirtyScene:
        fixture.documentDirty = true;
        fixture.sceneName = "DirtyPrototype.ductscene";
        fixture.diagnostic = "Dirty close guard should ask before leaving the workspace.";
        break;
    case UiLabFixturePreset::SaveAsRequired:
        fixture.documentDirty = true;
        fixture.saveAsRequired = true;
        fixture.sceneName = "Untitled.ductscene";
        fixture.diagnostic = "Save must route through Save As before closing.";
        break;
    case UiLabFixturePreset::BlockingDiagnostic:
        fixture.blockingDiagnostic = true;
        fixture.viewportTextureAvailable = false;
        fixture.diagnostic = "Blocking diagnostic fixture: viewport texture intentionally absent.";
        break;
    case UiLabFixturePreset::DpiChromeRestart:
        fixture.customChrome = true;
        fixture.dpiChromeRestartRequired = true;
        fixture.diagnostic = "Chrome metrics changed with DPI; restart warning must be visible.";
        break;
    }
    return fixture;
}

void ApplyUiLabWorkspacePreset(UiLabWorkspaceState& state, UiLabFixturePreset preset) {
    state.preset = preset;
    state.fixture = BuildUiLabWorkspaceFixture(preset);
    state.diagnostic = state.fixture.diagnostic;
    state.actions.Record("workspace", "preset", UiLabFixturePresetLabel(preset));
}

void ResetUiLabWorkspaceState(UiLabWorkspaceState& state) {
    state = UiLabWorkspaceState{};
    state.fixture = BuildUiLabWorkspaceFixture(state.preset);
}

} // namespace duct::ui_lab
