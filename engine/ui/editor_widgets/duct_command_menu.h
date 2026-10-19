#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

enum class CommandMenuItemKind : std::uint8_t {
    Command = 0,
    Group,
    Separator,
};

struct CommandMenuItem {
    CommandMenuItemKind kind = CommandMenuItemKind::Command;
    std::string_view id{};
    std::string_view label{};
    std::string_view shortcut{};
    std::string_view disabledReason{};
    bool disabled = false;
    std::optional<bool> checked{};
    std::span<const CommandMenuItem> children{};
};

enum class CommandMenuRegion : std::uint8_t { Ordinary, Viewport };

struct CommandMenuDesc {
    std::string_view popupId{};
    dgui::Vec2 origin{};
    std::span<const CommandMenuItem> items{};
    std::string_view title{};
    bool openRequested = false;
    bool interactionEnabled = true;
    CommandMenuRegion region = CommandMenuRegion::Ordinary;
};

struct CommandMenuResult {
    bool visible = false;
    std::optional<std::string_view> activatedId{};
};

/// Draws the catalog-approved command menu on a DGUI popup overlay.
///
/// The widget borrows item identities and labels for the current frame. It owns only popup
/// interaction; the caller copies `activatedId` into a typed intent before borrowed storage
/// expires.
[[nodiscard]] auto CommandMenu(const dgui::Context& context, dgui::Canvas& canvas,
                               const CommandMenuDesc& desc) -> Result<CommandMenuResult>;

} // namespace duct::editor_widgets
