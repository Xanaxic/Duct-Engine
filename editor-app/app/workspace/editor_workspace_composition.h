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
class Frame;
} // namespace duct::dgui

namespace duct::editor {

struct WorkspaceFrameDesc {
    const FrozenPaneRegistry& paneRegistry;
    const WorkspaceAcceptedState& acceptedState;
    const WorkspaceGeometry& geometry;
    std::span<const WorkspaceNodeId> roots;
    dgui::Frame& frame;
    WorkspaceFeedbackView feedback;
    WorkspaceHostId host = WorkspaceHostId::Primary();
    WorkspaceHostId pointerHost = WorkspaceHostId::Primary();
    std::uint64_t revision = 0;
    std::uint64_t geometryGeneration = 0;
    float frameDeltaSeconds = 0.0F;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
    bool productShell = false;
};

struct WorkspaceFrameResult {
    std::vector<WorkspaceIntent> intents;
};

[[nodiscard]] auto ComposeWorkspaceFrame(const WorkspaceFrameDesc& desc)
    -> Result<WorkspaceFrameResult>;

} // namespace duct::editor
