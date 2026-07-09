#pragma once

#include <string>

namespace duct::ui_tool_shell_reference {

enum class UiToolShellReferenceSelectionKind {
    None,
    DocumentRoot,
    ContainerNode,
    LabelNode,
    IconNode,
};

struct UiToolShellReferenceCanvasView {
    float zoom = 1.0F;
    float panX = 0.0F;
    float panY = 0.0F;
    float artboardWidth = 1440.0F;
    float artboardHeight = 900.0F;
    int forcedPreviewState = 0;
    int viewportPreset = 1;
    int dpiPreset = 2;
    bool showGrid = true;
    bool showRulers = true;
};

// Lab-private visual state only. This shell freezes a future workbench tool
// chrome layout; it is not a Duct Engine product UI reference and does not own
// real document / asset workflows.
struct UiToolShellReferenceAppState {
    UiToolShellReferenceCanvasView canvas;
    UiToolShellReferenceSelectionKind selection =
        UiToolShellReferenceSelectionKind::DocumentRoot;
    std::string runtimeDiagnostic;
    std::string dguiDiagnostic;
};

} // namespace duct::ui_tool_shell_reference
