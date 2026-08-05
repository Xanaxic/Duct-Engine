#pragma once

#include "editor_ui_preview_asset_browser.h"
#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_region_surface.h"

#include <string>
#include <vector>

namespace duct::editor {

struct EditorUiPreviewWorkTrayFrameModel {
    EditorUiPreviewAssetBrowserFrameModel assetBrowser{};
    std::vector<std::string> consoleStableIds;
    std::vector<EditorConsoleTranscriptEntryModel> consoleEntries;

    [[nodiscard]] auto Model(const EditorUiPreviewWorkspaceState& state) const
        -> Result<EditorWorkTrayRegionModel>;
};

[[nodiscard]] auto BuildEditorUiPreviewWorkTrayLayout(const EditorUiPreviewWorkspaceState& state,
                                                      const EditorUiPreviewLayout& layout)
    -> Result<EditorWorkTrayLayout>;
[[nodiscard]] auto ProjectEditorUiPreviewWorkTrayLayout(const EditorWorkTrayLayout& logicalLayout,
                                                        float outputScale)
    -> Result<EditorWorkTrayLayout>;
[[nodiscard]] auto
BuildEditorUiPreviewWorkTrayFrameModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorUiPreviewWorkTrayFrameModel>;
[[nodiscard]] auto
ApplyEditorUiPreviewWorkTrayRegionResult(EditorUiPreviewWorkspaceState& state,
                                         const EditorWorkTrayRegionResult& result) -> Result<void>;

} // namespace duct::editor
