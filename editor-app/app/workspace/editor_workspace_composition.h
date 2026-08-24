#pragma once

#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace duct::dgui {
class DguiFrame;
} // namespace duct::dgui

namespace duct::editor {

struct EditorWorkspaceFrameDesc {
    const FrozenEditorPaneRegistry& paneRegistry;
    const EditorWorkspaceAcceptedState& acceptedState;
    const EditorWorkspaceGeometry& geometry;
    EditorWorkspaceDockFeedbackView dockFeedback;
    dgui::DguiFrame& frame;
    std::chrono::steady_clock::time_point observedAt;
    std::uint64_t revision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorWorkspaceFrameResult {
    std::vector<EditorWorkspaceIntent> intents;
};

[[nodiscard]] auto ComposeEditorWorkspaceFrame(const EditorWorkspaceFrameDesc& desc)
    -> Result<EditorWorkspaceFrameResult>;

} // namespace duct::editor
