#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorWorkTrayTab : std::uint8_t {
    AssetBrowser,
    Console,
    OutputLog,
};

struct EditorWorkTrayFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorWorkTrayStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor browser = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor success = 0;
};

struct EditorWorkTrayModel {
    EditorWorkTrayTab activeTab = EditorWorkTrayTab::AssetBrowser;
    float preferredDrawerHeight = 300.0F;
    std::size_t outputErrorCount = 0;
    std::size_t backgroundTaskCount = 0;
    bool open = true;
};

struct EditorSetWorkTrayTabIntent {
    EditorWorkTrayTab tab = EditorWorkTrayTab::AssetBrowser;
};

struct EditorSetWorkTrayOpenIntent {
    bool open = true;
};

struct EditorSetWorkTrayDrawerHeightIntent {
    float height = 0.0F;
};

using EditorWorkTrayIntent = std::variant<EditorSetWorkTrayTabIntent, EditorSetWorkTrayOpenIntent,
                                          EditorSetWorkTrayDrawerHeightIntent>;

struct EditorWorkTrayDesc {
    EditorWorkTrayLayout layout{};
    EditorWorkTrayModel model{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayStyle style{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorWorkTrayResult {
    std::vector<EditorWorkTrayIntent> intents;
};

[[nodiscard]] auto IsValidEditorWorkTrayTab(EditorWorkTrayTab tab) noexcept -> bool;
[[nodiscard]] auto ValidateEditorWorkTrayModel(const EditorWorkTrayModel& model) -> Result<void>;
[[nodiscard]] auto DrawEditorWorkTray(dgui::DguiCanvas& canvas,
                                      const dgui::DguiContext& dguiContext,
                                      const EditorWorkTrayDesc& desc)
    -> Result<EditorWorkTrayResult>;

} // namespace duct::editor
