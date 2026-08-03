#pragma once

#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_surface.h"

namespace duct::editor {

struct EditorUiPreviewWorkTrayDesc {
    EditorWorkTrayLayout logicalLayout{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayStyle style{};
    EditorAssetBrowserStyle assetBrowserStyle{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

[[nodiscard]] auto BuildEditorUiPreviewWorkTrayLayout(const EditorUiPreviewWorkspaceState& state,
                                                      const EditorUiPreviewLayout& layout)
    -> Result<EditorWorkTrayLayout>;

[[nodiscard]] auto DrawEditorUiPreviewWorkTray(dgui::DguiCanvas& canvas,
                                               const dgui::DguiContext& dguiContext,
                                               EditorUiPreviewWorkspaceState& state,
                                               const EditorUiPreviewWorkTrayDesc& desc)
    -> Result<void>;
[[nodiscard]] auto ApplyEditorUiPreviewWorkTrayResult(EditorUiPreviewWorkspaceState& state,
                                                      const EditorWorkTrayResult& result)
    -> Result<void>;
[[nodiscard]] auto ApplyEditorUiPreviewConsoleResult(EditorUiPreviewWorkspaceState& state,
                                                     const EditorConsoleResult& result)
    -> Result<void>;
[[nodiscard]] auto ApplyEditorUiPreviewOutputLogResult(EditorUiPreviewWorkspaceState& state,
                                                       const EditorOutputLogResult& result)
    -> Result<void>;

} // namespace duct::editor
