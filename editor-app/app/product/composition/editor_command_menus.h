#pragma once

#include "editor-app/app/product/editor_product_settings.h"

#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"

#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

enum class CommandMenuSlot {
    None,
    Panels,
    Utilities,
    ResetWorkspace,
    ProjectSettings,
    Preferences,
    Profiler,
    StatsOverlay,
    ImportAsset,
    RenameEntity,
    Paste,
    PlacePointLight,
    PlaceSpotLight,
    PlaceRectangleLight
};

// Row id of a surface-owned slot; independent of the display label.
[[nodiscard]] constexpr auto CommandMenuSlotId(CommandMenuSlot slot) -> std::string_view {
    switch (slot) {
    case CommandMenuSlot::ImportAsset:
        return "file.import_asset";
    case CommandMenuSlot::RenameEntity:
        return "edit.rename_entity";
    case CommandMenuSlot::Paste:
        return "edit.paste";
    case CommandMenuSlot::PlacePointLight:
        return "create.light.place_point";
    case CommandMenuSlot::PlaceSpotLight:
        return "create.light.place_spot";
    case CommandMenuSlot::PlaceRectangleLight:
        return "create.light.place_rectangle";
    case CommandMenuSlot::Panels:
        return "window.panels";
    case CommandMenuSlot::Utilities:
        return "window.utilities";
    case CommandMenuSlot::ProjectSettings:
        return kProjectSettingsCommand;
    case CommandMenuSlot::Preferences:
        return kPreferencesCommand;
    case CommandMenuSlot::ResetWorkspace:
        return "window.reset_workspace_layout";
    case CommandMenuSlot::Profiler:
        return "duct.command.debug.profiler";
    case CommandMenuSlot::StatsOverlay:
        return "duct.command.debug.stats";
    case CommandMenuSlot::None:
        break;
    }
    return {};
}

struct CommandMenuDescription {
    std::string_view label;
    std::string_view stableName{};
    bool reserved = false;
    std::span<const CommandMenuDescription> children{};
    CommandMenuSlot slot = CommandMenuSlot::None;
    CommandMenuSlot viewportSlot = CommandMenuSlot::None;

    [[nodiscard]] constexpr auto Slot(bool viewport) const noexcept -> CommandMenuSlot {
        return viewport && viewportSlot != CommandMenuSlot::None ? viewportSlot : slot;
    }
};

extern const std::span<const CommandMenuDescription> kMainCommandMenus;
extern const std::span<const CommandMenuDescription* const> kContextCommandMenus;
extern const CommandMenuDescription& kViewportEmptyMenu;
extern const CommandMenuDescription& kViewportSelectedMenu;
extern const CommandMenuDescription& kHierarchyRowMenu;
extern const CommandMenuDescription& kHierarchyEmptyMenu;

struct CommandMenuTree {
    CommandMenuTree() = default;
    CommandMenuTree(const CommandMenuTree&) = delete;
    auto operator=(const CommandMenuTree&) -> CommandMenuTree& = delete;
    CommandMenuTree(CommandMenuTree&&) noexcept = default;
    auto operator=(CommandMenuTree&&) noexcept -> CommandMenuTree& = default;

    // Deques keep child spans and text views stable through append and tree moves.
    std::vector<editor_widgets::CommandMenuItem> items;
    std::deque<std::vector<editor_widgets::CommandMenuItem>> childLevels;
    std::deque<std::string> text;
};

[[nodiscard]] auto BuildCommandMenu(std::span<const CommandMenuDescription> descriptions,
                                    const editor_framework::CommandRegistry& commands,
                                    const editor_framework::BindingRegistry& bindings,
                                    const editor_framework::CommandInvokeContext& context,
                                    bool viewport = false) -> Result<CommandMenuTree>;

} // namespace duct::editor
