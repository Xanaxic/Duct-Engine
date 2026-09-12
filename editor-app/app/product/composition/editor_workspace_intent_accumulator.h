#pragma once

#include "editor-app/app/workspace/editor_workspace_composition.h"

#include <optional>
#include <vector>

namespace duct::editor {

// Merges Workspace intents from multiple hosts in one Draw. ProductSurface creates the
// instance; floating compose appends into the same object so move-before-release is shared.
struct WorkspaceIntentAccumulator {
    std::vector<workspace::Intent> intents;
    std::optional<workspace::MovePaneTabIntent> paneTabMove;
    std::optional<workspace::ReleasePaneTabIntent> paneTabRelease;
    std::optional<workspace::MovePaneGroupDragIntent> paneGroupMove;
    std::optional<workspace::ReleasePaneGroupDragIntent> paneGroupRelease;

    void Absorb(workspace::FrameResult result);
    [[nodiscard]] auto Finish() -> std::vector<workspace::Intent>;
};

} // namespace duct::editor
