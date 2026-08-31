#pragma once

#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::dgui {
class DguiFrame;
} // namespace duct::dgui

namespace duct::editor {

struct EditorWorkspaceFrameDesc {
    const FrozenEditorPaneRegistry& paneRegistry;
    const EditorWorkspaceAcceptedState& acceptedState;
    const EditorWorkspaceGeometry& geometry;
    std::span<const EditorWorkspaceNodeId> roots;
    dgui::DguiFrame& frame;
    EditorWorkspaceFeedbackView feedback;
    EditorWorkspaceHostId host = EditorWorkspaceHostId::Primary();
    EditorWorkspaceHostId pointerHost = EditorWorkspaceHostId::Primary();
    std::uint64_t revision = 0;
    std::uint64_t geometryGeneration = 0;
    float frameDeltaSeconds = 0.0F;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
    bool productShell = false;
};

struct EditorWorkspaceFrameResult {
    std::vector<EditorWorkspaceIntent> intents;
};

[[nodiscard]] auto ComposeEditorWorkspaceFrame(const EditorWorkspaceFrameDesc& desc)
    -> Result<EditorWorkspaceFrameResult>;

} // namespace duct::editor
