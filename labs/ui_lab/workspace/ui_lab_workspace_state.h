#pragma once

#include "labs/ui_lab/workspace/ui_lab_action_recorder.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <array>
#include <cstdint>
#include <string>

namespace duct::ui_lab {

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

template <std::size_t Size, std::size_t TextSize>
[[nodiscard]] constexpr auto MakeUiLabTextBuffer(const char (&text)[TextSize]) noexcept
    -> std::array<char, Size> {
    static_assert(Size > 0);
    std::array<char, Size> buffer{};
    const std::size_t copyCount = TextSize < Size ? TextSize : Size;
    for (std::size_t i = 0; i < copyCount; ++i) {
        buffer[i] = text[i];
    }
    buffer[Size - 1] = '\0';
    return buffer;
}

struct UiLabProjectManagerMockState {
    std::array<char, 96> search{};
    std::array<char, 96> newProjectName = MakeUiLabTextBuffer<96>("DuctLabProject");
    std::array<char, 192> newProjectParent =
        MakeUiLabTextBuffer<192>("D:\\DuctLab\\Projects");
    std::array<char, 192> openProjectPath =
        MakeUiLabTextBuffer<192>("D:\\DuctLab\\Projects\\Sample\\Sample.ductproj");
    std::array<char, 192> importProjectPath =
        MakeUiLabTextBuffer<192>("D:\\Import\\External.ductproj");
    std::array<char, 192> scanFolderPath = MakeUiLabTextBuffer<192>("D:\\DuctLab\\Scan");
    std::array<bool, 4> favorites{true, false, false, true};
    std::int32_t selectedRow = 0;
    // Drives the shared surface's modal lifecycle, mirroring the product
    // adapter's pendingModalKind. Set to NewProject/Import/Scan/OpenProjectPath
    // to open a modal; reset to None on confirm/cancel.
    editor::ui::ProjectManagerDialogKind pendingModalKind =
        editor::ui::ProjectManagerDialogKind::None;
};

struct UiLabWorkspaceState {
    UiLabFixturePreset preset = UiLabFixturePreset::CleanProject;
    UiLabWorkspaceFixture fixture;
    UiLabManualGateState manualGate;
    UiLabProjectManagerMockState manager;
    UiLabActionRecorder actions;
    std::string diagnostic;
};

[[nodiscard]] auto UiLabFixturePresetLabel(UiLabFixturePreset preset) noexcept -> const char*;
[[nodiscard]] auto BuildUiLabWorkspaceFixture(UiLabFixturePreset preset) -> UiLabWorkspaceFixture;
void ApplyUiLabWorkspacePreset(UiLabWorkspaceState& state, UiLabFixturePreset preset);
void ResetUiLabWorkspaceState(UiLabWorkspaceState& state);

} // namespace duct::ui_lab
