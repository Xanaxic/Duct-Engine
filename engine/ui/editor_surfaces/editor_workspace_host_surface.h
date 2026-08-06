#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_workspace_empty_surface.h"
#include "engine/ui/editor_widgets/duct_workspace_tab_strip.h"

#include <optional>

namespace duct::editor {

struct EditorWorkspaceHostSurfaceDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    editor_widgets::DuctWorkspaceTabStripDesc tabStrip{};
    bool primaryHost = false;
    bool restoreSceneAvailable = true;
    bool restoreAllAvailable = true;
};

struct EditorWorkspaceHostSurfaceLayout {
    dgui::DguiRect tabStripRect{};
    dgui::DguiRect contentRect{};
    bool empty = false;
};

struct EditorWorkspaceHostSurfaceResult {
    EditorWorkspaceHostSurfaceLayout layout{};
    editor_widgets::DuctWorkspaceTabStripResult tabStrip{};
    std::optional<EditorWorkspaceEmptySurfaceResult> empty{};
};

[[nodiscard]] auto BuildEditorWorkspaceHostSurfaceLayout(const EditorWorkspaceHostSurfaceDesc& desc)
    -> Result<EditorWorkspaceHostSurfaceLayout>;

[[nodiscard]] auto DrawEditorWorkspaceHostSurface(const dgui::DguiContext& context,
                                                  dgui::DguiCanvas& canvas,
                                                  const EditorWorkspaceHostSurfaceDesc& desc)
    -> Result<EditorWorkspaceHostSurfaceResult>;

} // namespace duct::editor
