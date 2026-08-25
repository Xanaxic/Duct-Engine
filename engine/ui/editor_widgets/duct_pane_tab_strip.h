#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor_widgets {

struct DuctPaneTabDesc {
    dgui::DguiId id{};
    std::string_view label{};
    std::optional<ui_theme::EditorIconRole> icon{};
    bool selected = false;
};

struct DuctPaneTabDragVisual {
    std::size_t sourceIndex = 0;
    dgui::DguiVec2 pointer{};
};

struct DuctPaneTabDropVisual {
    dgui::DguiVec2 pointer{};
    std::optional<std::size_t> insertionIndex;
    std::optional<DuctPaneTabDesc> incomingTab;
};

struct DuctPaneTabStripDesc {
    dgui::DguiRect availableRect{};
    std::span<const DuctPaneTabDesc> tabs{};
    std::optional<DuctPaneTabDragVisual> drag{};
    std::optional<DuctPaneTabDropVisual> drop{};
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct DuctPaneTabLayout {
    std::size_t sourceIndex = 0;
    dgui::DguiRect rect{};
};

struct DuctPaneTabStripLayout {
    dgui::DguiRect stripRect{};
    std::vector<DuctPaneTabLayout> tabs{};
    std::optional<dgui::DguiRect> unusedBackdropRect{};
    std::optional<dgui::DguiRect> sourcePlaceholderRect{};
    std::optional<dgui::DguiRect> ghostRect{};
    std::optional<dgui::DguiRect> incomingRect{};
    std::optional<std::size_t> insertionIndex{};
    std::optional<dgui::DguiRect> insertionLineRect{};
};

struct DuctPaneTabStripResult {
    DuctPaneTabStripLayout layout{};
    std::optional<std::size_t> pressedTabIndex{};
    std::optional<std::size_t> heldTabIndex{};
    std::optional<std::size_t> releasedTabIndex{};
};

/// Draws the complete tab strip for one Pane group. The strip owns compact Pane-tab geometry,
/// text elision, spacing, chrome, hit testing, and drag visuals. The foreground canvas keeps the
/// pointer Ghost above Pane content. Product composition retains Pane identity and translates
/// control facts into typed intents; the Workspace Session owns gesture and layout state.
[[nodiscard]] auto DuctPaneTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                    dgui::DguiCanvas& foregroundCanvas,
                                    const DuctPaneTabStripDesc& desc)
    -> Result<DuctPaneTabStripResult>;

} // namespace duct::editor_widgets
