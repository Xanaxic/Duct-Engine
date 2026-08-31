#pragma once

#include "editor_workspace_state.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>

namespace duct::dgui {
class DguiCanvas;
class DguiContext;
} // namespace duct::dgui

namespace duct::editor {

struct EditorPaneAvailabilityContext {
    std::uint64_t frameSerial = 0;
};

struct EditorPanePresentationState {
    bool focused = false;
    bool hovered = false;
};

struct EditorPaneDrawContext {
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const dgui::DguiContext& dguiContext;
    EditorWorkspaceLogicalRect contentRect;
    EditorPanePresentationState presentation;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

} // namespace duct::editor
