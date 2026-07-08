#pragma once

#include "engine/tools/ui_authoring/ui_authoring_document.h"

#include <array>
#include <filesystem>
#include <string>

namespace duct::ui_authoring_reference_shell {

struct UiAuthoringReferenceDiagnostics {
    std::string runtime;
    std::string dgui;
    std::string io;
    std::string document;
    ui_authoring::UiValidationReport validation;
};

enum class UiAuthoringReferenceSelectionKind {
    None,
    DocumentRoot,
    ContainerNode,
    LabelNode,
    IconNode,
};

struct UiAuthoringReferenceCanvasView {
    float zoom = 1.0F;
    float panX = 0.0F;
    float panY = 0.0F;
    float artboardWidth = 1440.0F;
    float artboardHeight = 900.0F;
    float dpiScale = 1.0F;
    int forcedPreviewState = 0;
    int viewportPreset = 1;
    int dpiPreset = 2;
    bool showGrid = true;
    bool showRulers = true;
};

struct UiAuthoringReferenceAppState {
    ui_authoring::UiAuthoringDocument document;
    bool hasDocument = false;
    bool hasUnsavedChanges = false;
    std::filesystem::path currentPath;
    UiAuthoringReferenceDiagnostics diagnostics;
    UiAuthoringReferenceCanvasView canvas;
    UiAuthoringReferenceSelectionKind selection = UiAuthoringReferenceSelectionKind::None;

    std::array<char, 260> pathBuffer{};
    std::array<char, 128> nameBuffer{};
    std::array<char, 128> labelBuffer{};

    ui_authoring::UiPublishState publishState = ui_authoring::UiPublishState::Draft;
    ui_authoring::UiButtonVariant variant = ui_authoring::UiButtonVariant::Secondary;
    std::array<bool, 6> stateCoverage{};
    bool previewDisabled = false;
    bool previewSelected = false;
};

void CreateNewButtonDocument(UiAuthoringReferenceAppState& state);
[[nodiscard]] auto OpenCurrentDuctWidget(UiAuthoringReferenceAppState& state) -> Result<void>;
[[nodiscard]] auto SaveCurrentDuctWidget(UiAuthoringReferenceAppState& state) -> Result<void>;
void ApplyEditorFieldsToDocument(UiAuthoringReferenceAppState& state);
void SyncEditorFieldsFromDocument(UiAuthoringReferenceAppState& state);
void ValidateCurrentDocument(UiAuthoringReferenceAppState& state);

} // namespace duct::ui_authoring_reference_shell
