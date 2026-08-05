#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_surface.h"

#include <variant>
#include <vector>

namespace duct::editor {

// Work Tray tabs are a stable region, not mutually exclusive product routes. Keeping every
// borrowed content model available preserves same-frame tab switching without storing state in the
// surface or asking the application layer to redraw a second time.
struct EditorWorkTrayRegionModel {
    EditorWorkTrayModel tray{};
    EditorAssetBrowserModel assetBrowser{};
    EditorAssetBrowserUiState assetBrowserUiState{};
    EditorConsoleModel console{};
    EditorOutputLogModel outputLog{};
};

struct EditorWorkTrayRegionStyle {
    EditorWorkTrayStyle tray{};
    EditorAssetBrowserStyle assetBrowser{};
};

struct EditorWorkTrayRegionDesc {
    EditorWorkTrayLayout layout{};
    EditorWorkTrayRegionModel model{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayRegionStyle style{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

using EditorWorkTrayRegionIntent = std::variant<EditorWorkTrayIntent, EditorAssetBrowserIntent,
                                                EditorConsoleIntent, EditorOutputLogIntent>;

struct EditorWorkTrayRegionResult {
    std::vector<EditorWorkTrayRegionIntent> intents;
};

[[nodiscard]] auto ValidateEditorWorkTrayRegion(const EditorWorkTrayRegionDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawEditorWorkTrayRegion(dgui::DguiCanvas& canvas,
                                            const dgui::DguiContext& dguiContext,
                                            const EditorWorkTrayRegionDesc& desc)
    -> Result<EditorWorkTrayRegionResult>;

} // namespace duct::editor
