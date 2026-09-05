#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctCommandMenuItemKind : std::uint8_t {
    Command = 0,
    Group,
    Separator,
};

struct DuctCommandMenuItem {
    DuctCommandMenuItemKind kind = DuctCommandMenuItemKind::Command;
    std::string_view id{};
    std::string_view label{};
    bool disabled = false;
    std::optional<bool> checked{};
    std::span<const DuctCommandMenuItem> children{};
};

struct DuctCommandMenuDesc {
    std::string_view popupId{};
    dgui::DguiVec2 origin{};
    std::span<const DuctCommandMenuItem> items{};
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct DuctCommandMenuResult {
    bool visible = false;
    std::optional<std::string_view> activatedId{};
};

/// Draws the catalog-approved command menu on a DGUI popup overlay.
///
/// The widget borrows item identities and labels for the current frame. It owns only popup
/// interaction; the caller copies `activatedId` into a typed intent before borrowed storage
/// expires.
[[nodiscard]] auto DuctCommandMenu(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                   const DuctCommandMenuDesc& desc)
    -> Result<DuctCommandMenuResult>;

} // namespace duct::editor_widgets
