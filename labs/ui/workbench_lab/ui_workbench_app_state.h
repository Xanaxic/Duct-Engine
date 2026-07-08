#pragma once

#include "engine/tools/ui_authoring/ui_authoring_document.h"

#include <array>
#include <filesystem>
#include <string>

namespace duct::ui_workbench_lab {

struct UiWorkbenchDiagnostics {
    std::string runtime;
    std::string dgui;
    std::string io;
    std::string document;
    ui_authoring::UiValidationReport validation;
};

struct UiWorkbenchAppState {
    ui_authoring::UiAuthoringDocument document;
    bool hasDocument = false;
    std::filesystem::path currentPath;
    UiWorkbenchDiagnostics diagnostics;

    std::array<char, 260> pathBuffer{};
    std::array<char, 128> nameBuffer{};
    std::array<char, 128> labelBuffer{};

    ui_authoring::UiPublishState publishState = ui_authoring::UiPublishState::Draft;
    ui_authoring::UiButtonVariant variant = ui_authoring::UiButtonVariant::Secondary;
    std::array<bool, 6> stateCoverage{};
    bool previewDisabled = false;
    bool previewSelected = false;
};

void CreateNewButtonDocument(UiWorkbenchAppState& state);
[[nodiscard]] auto OpenCurrentDuctWidget(UiWorkbenchAppState& state) -> Result<void>;
[[nodiscard]] auto SaveCurrentDuctWidget(UiWorkbenchAppState& state) -> Result<void>;
void ApplyEditorFieldsToDocument(UiWorkbenchAppState& state);
void SyncEditorFieldsFromDocument(UiWorkbenchAppState& state);
void ValidateCurrentDocument(UiWorkbenchAppState& state);

} // namespace duct::ui_workbench_lab
