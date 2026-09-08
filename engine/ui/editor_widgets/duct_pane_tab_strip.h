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

struct PaneTabDesc {
    dgui::Id id{};
    std::string_view label{};
    std::optional<ui_theme::EditorIconRole> icon{};
    bool selected = false;
};

struct PaneTabDragVisual {
    std::size_t sourceIndex = 0;
    dgui::Vec2 pointer{};
};

struct PaneTabDropVisual {
    dgui::Vec2 pointer{};
    std::optional<std::size_t> insertionIndex{};
    std::vector<PaneTabDesc> incomingTabs{};
};

struct PaneGroupDragVisual {
    dgui::Vec2 pointer{};
};

struct PaneTabStripDesc {
    dgui::Rect availableRect{};
    std::span<const PaneTabDesc> tabs{};
    std::optional<PaneTabDragVisual> drag{};
    std::optional<PaneTabDropVisual> drop{};
    std::optional<PaneGroupDragVisual> groupDrag{};
    dgui::InputState input{};
    bool interactionEnabled = true;
    bool groupDragHandlePressed = false;
    bool hideGroupDragHandle = false;
    dgui::Id groupDragHandleId{};
    ui_runtime::UiLayoutScale scale;
};

struct PaneTabLayout {
    std::size_t sourceIndex = 0;
    dgui::Rect rect{};
};

struct PaneTabStripLayout {
    dgui::Rect stripRect{};
    std::vector<PaneTabLayout> tabs{};
    std::optional<dgui::Rect> unusedBackdropRect{};
    std::optional<dgui::Rect> sourcePlaceholderRect{};
    std::optional<dgui::Rect> ghostRect{};
    std::vector<dgui::Rect> ghostRects{};
    std::optional<dgui::Rect> incomingRect{};
    std::optional<std::size_t> insertionIndex{};
    std::optional<dgui::Rect> insertionLineRect{};
    std::optional<dgui::Rect> groupDragHandleRect{};
};

struct PaneTabStripResult {
    PaneTabStripLayout layout{};
    std::optional<std::size_t> pressedTabIndex{};
    std::optional<std::size_t> heldTabIndex{};
    std::optional<std::size_t> releasedTabIndex{};
    bool pressedGroupDragHandle = false;
    bool heldGroupDragHandle = false;
    bool releasedGroupDragHandle = false;
};

/// Draws the complete tab strip for one Pane group. The strip owns compact Pane-tab geometry,
/// text elision, spacing, chrome, hit testing, and drag visuals. A frame-owned pointer preview
/// keeps the Ghost visible across native windows. Product composition retains Pane identity and
/// translates control facts into typed intents; the Workspace Session owns gesture and layout
/// state.
[[nodiscard]] auto PaneTabStrip(dgui::Frame& frame, dgui::Canvas& canvas,
                                    const PaneTabStripDesc& desc)
    -> Result<PaneTabStripResult>;

} // namespace duct::editor_widgets
