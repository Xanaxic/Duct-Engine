#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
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

struct DuctPaneTabStripDesc {
    dgui::DguiRect availableRect{};
    std::span<const DuctPaneTabDesc> tabs{};
    bool interactionEnabled = true;
    float scale = 1.0F;
};

struct DuctPaneTabLayout {
    std::size_t sourceIndex = 0;
    dgui::DguiRect rect{};
};

struct DuctPaneTabStripLayout {
    dgui::DguiRect stripRect{};
    std::vector<DuctPaneTabLayout> tabs{};
};

struct DuctPaneTabStripResult {
    DuctPaneTabStripLayout layout{};
    std::optional<std::size_t> heldTabIndex{};
};

/// Draws the complete tab strip for one Pane group. The strip owns compact Pane-tab geometry,
/// text elision, spacing, chrome, and hit testing. Product composition retains Pane identity,
/// activation policy, drag transactions, and layout state.
[[nodiscard]] auto DuctPaneTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                    const DuctPaneTabStripDesc& desc)
    -> Result<DuctPaneTabStripResult>;

} // namespace duct::editor_widgets
