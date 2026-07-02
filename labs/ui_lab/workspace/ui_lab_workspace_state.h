#pragma once

#include "labs/ui_lab/workspace/ui_lab_action_recorder.h"

#include <array>
#include <cstdint>
#include <string>

namespace duct::ui_lab {

enum class UiLabWorkspaceMode : std::uint8_t {
    ProjectLauncher,
    EditorWorkspace,
    WindowChrome,
};

enum class UiLabFixturePreset : std::uint8_t {
    CleanProject,
    DirtyScene,
    SaveAsRequired,
    BlockingDiagnostic,
    DpiChromeRestart,
};

struct UiLabWorkspaceFixture {
    bool hasProject = true;
    bool documentDirty = false;
    bool saveAsRequired = false;
    bool blockingDiagnostic = false;
    bool viewportTextureAvailable = true;
    bool customChrome = true;
    bool dpiChromeRestartRequired = false;
    std::string projectName = "DuctLabProject";
    std::string sceneName = "Prototype.ductscene";
    std::string diagnostic;
};

struct UiLabManualGateState {
    std::array<bool, 7> checklist{};
    std::array<char, 192> notes{};
};

struct UiLabWorkspaceState {
    UiLabWorkspaceMode mode = UiLabWorkspaceMode::ProjectLauncher;
    UiLabFixturePreset preset = UiLabFixturePreset::CleanProject;
    UiLabWorkspaceFixture fixture;
    UiLabManualGateState manualGate;
    UiLabActionRecorder actions;
    std::string diagnostic;
};

[[nodiscard]] auto UiLabWorkspaceModeLabel(UiLabWorkspaceMode mode) noexcept -> const char*;
[[nodiscard]] auto UiLabFixturePresetLabel(UiLabFixturePreset preset) noexcept -> const char*;
[[nodiscard]] auto BuildUiLabWorkspaceFixture(UiLabFixturePreset preset) -> UiLabWorkspaceFixture;
void ApplyUiLabWorkspacePreset(UiLabWorkspaceState& state, UiLabFixturePreset preset);
void ResetUiLabWorkspaceState(UiLabWorkspaceState& state);

} // namespace duct::ui_lab
