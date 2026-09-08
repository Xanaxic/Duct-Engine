#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_workspace_empty_surface.h"
#include "engine/ui/editor_widgets/duct_workspace_tab_strip.h"

#include <optional>

namespace duct::editor {

struct WorkspaceHostSurfaceDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    editor_widgets::WorkspaceTabStripDesc tabStrip;
    bool primaryHost = false;
    bool restoreSceneAvailable = true;
    bool restoreAllAvailable = true;
};

struct WorkspaceHostSurfaceLayout {
    dgui::Rect tabStripRect{};
    dgui::Rect contentRect{};
    bool empty = false;
};

struct WorkspaceHostSurfaceResult {
    WorkspaceHostSurfaceLayout layout{};
    editor_widgets::WorkspaceTabStripResult tabStrip{};
    std::optional<WorkspaceEmptySurfaceResult> empty{};
};

[[nodiscard]] auto BuildWorkspaceHostSurfaceLayout(const WorkspaceHostSurfaceDesc& desc)
    -> Result<WorkspaceHostSurfaceLayout>;

[[nodiscard]] auto DrawWorkspaceHostSurface(const dgui::Context& context,
                                                  dgui::Canvas& canvas,
                                                  const WorkspaceHostSurfaceDesc& desc)
    -> Result<WorkspaceHostSurfaceResult>;

} // namespace duct::editor
