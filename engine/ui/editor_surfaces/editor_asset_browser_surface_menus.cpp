#include "engine/ui/editor_surfaces/editor_asset_browser_surface_internal.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::asset_browser {

namespace {

[[nodiscard]] auto ClearClosedContextMenu(DrawContext& context, std::string_view popupId,
                                          ContextMenuKind kind, bool openRequested)
    -> Result<void> {
    if (openRequested || context.desc.uiState.contextMenu.kind != kind) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.dguiContext, popupId));
    if (!open) {
        context.result.intents.emplace_back(SetContextMenuIntent{});
    }
    return Result<void>::Ok();
}

struct MenuCommand {
    std::string_view id{};
    std::string_view label{};
    bool disabled = false;
    Action action{};
};

[[nodiscard]] auto CommandMenuItems(std::span<const MenuCommand> commands)
    -> std::vector<editor_widgets::CommandMenuItem> {
    std::vector<editor_widgets::CommandMenuItem> items;
    items.reserve(commands.size());
    for (const auto& command : commands) {
        items.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Command,
            .id = command.id,
            .label = command.label,
            .disabled = command.disabled,
        });
    }
    return items;
}

void ApplyActivatedAssetCommand(DrawContext& context, std::span<const MenuCommand> commands,
                                std::optional<std::string_view> activatedId) {
    if (!activatedId.has_value()) {
        return;
    }
    for (const auto& command : commands) {
        if (command.id == *activatedId) {
            context.result.intents.emplace_back(RequestActionIntent{.action = command.action});
            return;
        }
    }
}

[[nodiscard]] auto IsRootFolder(const Model& model, std::string_view stableId) noexcept -> bool {
    const auto found =
        std::find_if(model.folders.begin(), model.folders.end(),
                     [&](const auto& folder) { return folder.stableId == stableId; });
    return found != model.folders.end() && found->parentIndex == kNoFolder;
}

} // namespace

[[nodiscard]] auto DrawAddMenu(DrawContext& context, const Rect& trigger, bool openRequested)
    -> Result<void> {
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool contentCommands = CurrentFolderAllowsContentCommands(context.desc.model);
    const std::array commands{
        MenuCommand{
            .id = "new_folder",
            .label = "New Folder",
            .disabled =
                !context.desc.capabilities.createFolder || !interactionEnabled || !contentCommands,
            .action = Action::NewFolder,
        },
        MenuCommand{
            .id = "import",
            .label = "Import…",
            .disabled =
                !context.desc.capabilities.importAssets || !interactionEnabled || !contentCommands,
            .action = Action::Import,
        },
    };
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context.dguiContext, context.canvas,
                                   {.popupId = kAddMenuPopupId,
                                    .origin = {.x = trigger.x, .y = trigger.y + trigger.height},
                                    .items = items,
                                    .openRequested = openRequested,
                                    .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(
            NewFolderIntent{.parentFolderId = std::string(context.desc.model.currentFolderId)});
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawFolderContextMenu(DrawContext& context) -> Result<void> {
    const auto& session =
        context.menuRequest ? *context.menuRequest : context.desc.uiState.contextMenu;
    if (session.kind != ContextMenuKind::Folder) {
        return Result<void>::Ok();
    }
    const bool openRequested = context.menuRequest.has_value();
    const auto& target = session.targetId;
    const auto presentation = session.presentation;
    if (target.empty() || !FolderAllowsContentCommands(context.desc.model, target)) {
        return Result<void>::Ok();
    }
    const auto popupId = std::string(kFolderContextPopupId) + ":" + target;
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool root = IsRootFolder(context.desc.model, target);
    const bool canCreate = context.desc.capabilities.createFolder && interactionEnabled;
    const bool canRename = context.desc.capabilities.beginRename && interactionEnabled;
    std::vector<MenuCommand> commands;
    commands.push_back({
        .id = "new_folder",
        .label = "New Folder",
        .disabled = !canCreate,
        .action = Action::NewFolder,
    });
    if (!root) {
        commands.push_back({
            .id = "rename",
            .label = "Rename",
            .disabled = !canRename,
            .action = Action::Rename,
        });
        commands.push_back({
            .id = "delete",
            .label = "Delete",
            .disabled = !context.desc.capabilities.trashAssets || !interactionEnabled,
            .action = Action::Trash,
        });
    }
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(NewFolderIntent{.parentFolderId = target});
    } else if (menu.activatedId == "rename") {
        context.result.intents.emplace_back(
            BeginRenameIntent{.stableId = target, .presentation = presentation});
    } else if (menu.activatedId == "delete") {
        context.result.intents.emplace_back(TrashFolderIntent{.stableId = target});
    }
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Folder, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawContentContextMenu(DrawContext& context) -> Result<void> {
    const auto& session =
        context.menuRequest ? *context.menuRequest : context.desc.uiState.contextMenu;
    if (session.kind != ContextMenuKind::Content) {
        return Result<void>::Ok();
    }
    const bool openRequested = context.menuRequest.has_value();
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool contentCommands = CurrentFolderAllowsContentCommands(context.desc.model);
    const std::array commands{
        MenuCommand{
            .id = "new_folder",
            .label = "New Folder",
            .disabled =
                !context.desc.capabilities.createFolder || !interactionEnabled || !contentCommands,
            .action = Action::NewFolder,
        },
        MenuCommand{
            .id = "import",
            .label = "Import…",
            .disabled =
                !context.desc.capabilities.importAssets || !interactionEnabled || !contentCommands,
            .action = Action::Import,
        },
    };
    const auto items = CommandMenuItems(commands);
    const auto popupId = std::string(kContentContextPopupId) + ":" + session.targetId;
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(NewFolderIntent{.parentFolderId = session.targetId});
        DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Content, openRequested));
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Content, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAssetContextMenu(DrawContext& context) -> Result<void> {
    const auto& session =
        context.menuRequest ? *context.menuRequest : context.desc.uiState.contextMenu;
    if (session.kind != ContextMenuKind::Asset) {
        return Result<void>::Ok();
    }
    const bool openRequested = context.menuRequest.has_value();
    const auto presentation = session.presentation;
    const AssetModel* target = FindAsset(context.desc.model, session.targetId);
    if (target == nullptr) {
        return Result<void>::Ok();
    }
    const auto popupId = std::string(kAssetContextPopupId) + ":" + std::string(target->stableId);
    const bool interactionEnabled = context.desc.interactionEnabled;
    std::vector<MenuCommand> commands;
    if (target->trashed) {
        commands.push_back({
            .id = "restore",
            .label = "Restore",
            .disabled = !context.desc.capabilities.restoreAssets || !interactionEnabled,
            .action = Action::Restore,
        });
    } else {
        commands.push_back({
            .id = "reimport",
            .label = "Reimport",
            .disabled = !context.desc.capabilities.reimport || !target->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Reimport,
        });
        commands.push_back({
            .id = "rename",
            .label = "Rename",
            .disabled = !context.desc.capabilities.beginRename || !target->sourceAvailable ||
                        !target->parentStableId.empty() || !interactionEnabled,
            .action = Action::Rename,
        });
        commands.push_back({
            .id = "move",
            .label = "Move",
            .disabled = !context.desc.capabilities.moveAssets || !target->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Move,
        });
        commands.push_back({
            .id = "trash",
            .label = "Delete",
            .disabled = !context.desc.capabilities.trashAssets || !target->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Trash,
        });
    }
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "rename") {
        context.result.intents.emplace_back(BeginRenameIntent{
            .stableId = std::string(target->stableId), .presentation = presentation});
        DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Asset, openRequested));
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Asset, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawFilterMenu(DrawContext& parent, const Rect& toolbar) -> Result<void> {
    if (parent.filterMenuRequested)
        DUCT_TRY(dgui::OpenPopup(parent.dguiContext, kFilterMenuPopupId));
    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(parent.dguiContext, kFilterMenuPopupId));
    if (!open) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto controls, ComputeToolbarLayout(ToDguiRect(toolbar), parent.scale));
    constexpr std::array<std::string_view, 5> kLabels{"All assets", "Static Mesh", "Scene",
                                                      "Material", "Texture"};
    const float itemHeight = Scaled(parent, 23.0F);
    const Rect filterControl = ToRect(controls.filter);
    const Rect menu{filterControl.x, toolbar.y + toolbar.height + Scaled(parent, 2.0F),
                    Scaled(parent, 120.0F),
                    Scaled(parent, 6.0F) + itemHeight * static_cast<float>(kLabels.size())};
    DUCT_TRY(dgui::SetNextWindowPosition(parent.dguiContext, {menu.x, menu.y}));
    DUCT_TRY(dgui::SetNextWindowSize(parent.dguiContext, {menu.width, menu.height}));
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::StyleScope::Begin(parent.dguiContext, {.preset = dgui::StylePreset::Popup,
                                                     .padding = {0, 0},
                                                     .firstColor = parent.desc.style.popup,
                                                     .secondColor = parent.desc.style.borderStrong,
                                                     .popupRounding = Scaled(parent, 2.0F)}));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::Begin(parent.dguiContext, {.stableId = kFilterMenuPopupId,
                                                                 .noResize = true,
                                                                 .noMove = true,
                                                                 .noScrollbar = true,
                                                                 .noScrollWithMouse = true,
                                                                 .autoResize = false}));
    if (!popup.IsVisible())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto canvas, parent.canvas.CreateForActiveWindow());
    DrawContext context{canvas, parent.dguiContext, parent.desc, {}, parent.scale};
    DUCT_TRY(Fill(context, menu, context.desc.style.popup, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, menu, context.desc.style.borderStrong, Scaled(context, 2.0F),
                    context.scale.Value()));
    for (std::size_t index = 0; index < kLabels.size(); ++index) {
        const Rect item{menu.x + Scaled(context, 3.0F),
                        menu.y + Scaled(context, 3.0F) + static_cast<float>(index) * itemHeight,
                        menu.width - Scaled(context, 6.0F), itemHeight};
        const std::string id = "editor.asset_browser.filter_menu." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, item));
        const bool selected = static_cast<std::size_t>(context.desc.model.filter) == index;
        if (selected || interaction.hovered) {
            DUCT_TRY(
                Fill(context, item,
                     selected ? context.desc.style.surfaceSelected : context.desc.style.raisedHover,
                     context.scale.Value()));
        }
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.body, item, kLabels[index],
            selected ? context.desc.style.text : context.desc.style.textSecondary, 7.0F));
        if (interaction.pressed) {
            context.result.intents.emplace_back(
                SetFilterIntent{.filter = static_cast<Filter>(index)});
            DUCT_TRY(dgui::CloseCurrentPopup(context.dguiContext));
        }
    }
    parent.result.intents.insert(parent.result.intents.end(),
                                 std::make_move_iterator(context.result.intents.begin()),
                                 std::make_move_iterator(context.result.intents.end()));
    DUCT_TRY(popup.End());
    return style.End();
}

} // namespace duct::editor::asset_browser
