#pragma once

#include "editor_workspace_state.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>

namespace duct::dgui {
class Canvas;
class Context;
} // namespace duct::dgui

namespace duct::editor {

struct PaneAvailabilityContext {
    std::uint64_t frameSerial = 0;
};

struct PanePresentationState {
    bool focused = false;
    bool hovered = false;
};

struct PaneDrawContext {
    dgui::Canvas& canvas;
    dgui::Canvas& foregroundCanvas;
    const dgui::Context& dguiContext;
    WorkspaceLogicalRect contentRect;
    PanePresentationState presentation;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

} // namespace duct::editor
