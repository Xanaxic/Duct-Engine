#pragma once

#include "editor_workspace_state.h"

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
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

} // namespace duct::editor
