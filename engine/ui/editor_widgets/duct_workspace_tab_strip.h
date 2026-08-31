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

struct DuctWorkspaceTabId {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    friend constexpr auto operator==(DuctWorkspaceTabId, DuctWorkspaceTabId) noexcept
        -> bool = default;
};

struct DuctWorkspaceTabItemDesc {
    DuctWorkspaceTabId id{};
    std::string_view label{};
    bool disabled = false;
};

enum class DuctWorkspaceTabContextAction : std::uint8_t {
    ReturnToMainWindow,
    MoveToWindow,
    MoveToNewWindow,
    ResetWorkspaceLayout,
    CloseWorkspace,
};

struct DuctWorkspaceTabContextActionDesc {
    DuctWorkspaceTabContextAction action = DuctWorkspaceTabContextAction::ReturnToMainWindow;
    std::string_view label{};
    bool enabled = true;
};

struct DuctWorkspaceTabDragVisual {
    DuctWorkspaceTabId workspace{};
    dgui::DguiVec2 pointer{};
    bool sourceIsThisHost = false;
    bool acceptsDrop = false;
};

struct DuctWorkspaceTabStripMetrics {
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

struct DuctWorkspaceTabLayoutItem {
    std::size_t sourceIndex = 0;
    dgui::DguiRect rect{};
};

struct DuctWorkspaceTabStripLayout {
    dgui::DguiRect stripRect{};
    std::vector<DuctWorkspaceTabLayoutItem> visibleTabs{};
    std::vector<std::size_t> overflowedIndices{};
    std::optional<dgui::DguiRect> overflowButtonRect{};
    std::optional<dgui::DguiRect> ghostPlaceholderRect{};
    std::optional<std::size_t> insertionIndex{};
    std::optional<dgui::DguiRect> insertionLineRect{};
};

struct DuctWorkspaceTabStripDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::span<const DuctWorkspaceTabItemDesc> tabs{};
    std::optional<DuctWorkspaceTabId> activeTab{};
    std::optional<DuctWorkspaceTabId> contextMenuTab{};
    std::optional<DuctWorkspaceTabDragVisual> drag{};
    dgui::DguiInputState input{};
    DuctWorkspaceTabStripMetrics metrics{};
    std::size_t otherHostCount = 0;
    bool primaryHost = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct DuctWorkspaceTabStripResult {
    DuctWorkspaceTabStripLayout layout{};
    std::optional<DuctWorkspaceTabId> activatedTab{};
    std::optional<DuctWorkspaceTabId> heldTab{};
    std::optional<DuctWorkspaceTabId> openContextMenuFor{};
    std::optional<DuctWorkspaceTabId> contextActionWorkspace{};
    std::optional<DuctWorkspaceTabContextAction> contextAction{};
    std::optional<std::size_t> dropIndex{};
    bool overflowPressed = false;
};

[[nodiscard]] auto BuildDuctWorkspaceTabStripLayout(const DuctWorkspaceTabStripDesc& desc)
    -> Result<DuctWorkspaceTabStripLayout>;

[[nodiscard]] auto BuildDuctWorkspaceTabContextActions(bool primaryHost, std::size_t otherHostCount)
    -> std::vector<DuctWorkspaceTabContextActionDesc>;

[[nodiscard]] auto DuctWorkspaceTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                         const DuctWorkspaceTabStripDesc& desc)
    -> Result<DuctWorkspaceTabStripResult>;

} // namespace duct::editor_widgets
