#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor_widgets {

struct WorkspaceTabId {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    friend constexpr auto operator==(WorkspaceTabId, WorkspaceTabId) noexcept
        -> bool = default;
};

struct WorkspaceTabItemDesc {
    WorkspaceTabId id{};
    std::string_view label{};
    bool disabled = false;
};

enum class WorkspaceTabContextAction : std::uint8_t {
    ReturnToMainWindow,
    MoveToWindow,
    MoveToNewWindow,
    ResetWorkspaceLayout,
    CloseWorkspace,
};

struct WorkspaceTabContextActionDesc {
    WorkspaceTabContextAction action = WorkspaceTabContextAction::ReturnToMainWindow;
    std::string_view label{};
    bool enabled = true;
};

struct WorkspaceTabDragVisual {
    WorkspaceTabId workspace{};
    dgui::Vec2 pointer{};
    bool sourceIsThisHost = false;
    bool acceptsDrop = false;
};

struct WorkspaceTabStripMetrics {
    float height = 34.0F;
    float minimumTabWidth = 92.0F;
    float preferredTabWidth = 132.0F;
    float maximumTabWidth = 176.0F;
    float overflowButtonWidth = 32.0F;
    float textInset = 12.0F;
    float topAccentThickness = 1.0F;
    float bottomAccentThickness = 2.0F;
    float insertionLineThickness = 2.0F;
};

struct WorkspaceTabLayoutItem {
    std::size_t sourceIndex = 0;
    dgui::Rect rect{};
};

struct WorkspaceTabStripLayout {
    dgui::Rect stripRect{};
    std::vector<WorkspaceTabLayoutItem> visibleTabs{};
    std::vector<std::size_t> overflowedIndices{};
    std::optional<dgui::Rect> overflowButtonRect{};
    std::optional<dgui::Rect> ghostPlaceholderRect{};
    std::optional<std::size_t> insertionIndex{};
    std::optional<dgui::Rect> insertionLineRect{};
};

struct WorkspaceTabStripDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    std::span<const WorkspaceTabItemDesc> tabs{};
    std::optional<WorkspaceTabId> activeTab{};
    std::optional<WorkspaceTabId> contextMenuTab{};
    std::optional<WorkspaceTabDragVisual> drag{};
    dgui::InputState input{};
    WorkspaceTabStripMetrics metrics{};
    std::size_t otherHostCount = 0;
    bool primaryHost = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct WorkspaceTabStripResult {
    WorkspaceTabStripLayout layout{};
    std::optional<WorkspaceTabId> activatedTab{};
    std::optional<WorkspaceTabId> heldTab{};
    std::optional<WorkspaceTabId> openContextMenuFor{};
    std::optional<WorkspaceTabId> contextActionWorkspace{};
    std::optional<WorkspaceTabContextAction> contextAction{};
    std::optional<std::size_t> dropIndex{};
    bool overflowPressed = false;
};

[[nodiscard]] auto BuildWorkspaceTabStripLayout(const WorkspaceTabStripDesc& desc)
    -> Result<WorkspaceTabStripLayout>;

[[nodiscard]] auto BuildWorkspaceTabContextActions(bool primaryHost, std::size_t otherHostCount)
    -> std::vector<WorkspaceTabContextActionDesc>;

[[nodiscard]] auto WorkspaceTabStrip(const dgui::Context& context, dgui::Canvas& canvas,
                                         const WorkspaceTabStripDesc& desc)
    -> Result<WorkspaceTabStripResult>;

} // namespace duct::editor_widgets
