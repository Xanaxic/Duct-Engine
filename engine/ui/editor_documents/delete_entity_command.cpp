#include "engine/ui/editor_documents/delete_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"
#include "engine/ui/editor_framework/editor_composite_command.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor_documents {

namespace {

[[nodiscard]] auto ResolveRoot(scene::World& world, core::SceneEntityId rootId,
                               std::string_view commandName) -> Result<ecs::EntityHandle> {
    const auto root = world.FindBySceneId(rootId);
    if (!root.has_value()) {
        return Result<ecs::EntityHandle>::Err(ErrorCode::EntityNotFound,
                                              std::string(commandName) +
                                                  ": root SceneEntityId not found in SceneWorld",
                                              duct::ErrorSubsystem::Editor);
    }
    return Result<ecs::EntityHandle>::Ok(*root);
}

} // namespace

auto DeleteEntityCommand::Create(scene::World& world, core::SceneEntityId rootId)
    -> Result<std::unique_ptr<DeleteEntityCommand>> {
    auto root = ResolveRoot(world, rootId, "DeleteEntityCommand::Create");
    if (root.IsErr()) {
        return Result<std::unique_ptr<DeleteEntityCommand>>::Err(std::move(root).TakeError());
    }
    return world.CaptureSubtree(root.Unwrap()).Map([&](auto subtree) {
        return std::unique_ptr<DeleteEntityCommand>(
            new DeleteEntityCommand(rootId, std::move(subtree)));
    });
}

auto DeleteEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    auto worldResult = detail::ResolveSceneWorld(ctx, "DeleteEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto rootResult = ResolveRoot(world, rootId_, "DeleteEntityCommand");
    if (rootResult.IsErr()) {
        return Result<void>::Err(std::move(rootResult).TakeError());
    }
    const auto root = rootResult.Unwrap();

    // Earlier members of a compound delete may have changed the set's member positions.
    if (!world.GetSelectionSets().empty()) {
        DUCT_TRY_ASSIGN(auto current, world.CaptureSubtree(root));
        DUCT_TRY(world.DestroyEntity(root));
        snapshot_ = std::move(current);
        return Result<void>::Ok();
    }
    return world.DestroyEntity(root);
}

auto DeleteEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::ResolveSceneWorld(ctx, "DeleteEntityCommand").AndThen([&](auto world) {
        return world->RestoreSubtree(snapshot_);
    });
}

auto DeleteEntityCommand::Label() const -> std::string_view {
    return "Delete Entity";
}

auto CreateDeleteEntitiesCommand(scene::World& world, std::span<const core::SceneEntityId> selected)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    if (selected.empty()) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
            ErrorCode::InvalidData, "Delete requires a selection", ErrorSubsystem::Editor);
    }
    struct Root {
        core::SceneEntityId id;
        std::optional<std::size_t> siblingIndex{};
    };
    std::vector<Root> ordered;
    ordered.reserve(selected.size());
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    for (const auto id : roots) {
        DUCT_TRY_ASSIGN(auto handle, ResolveRoot(world, id, "CreateDeleteEntitiesCommand"));
        Root root{.id = id};
        DUCT_TRY_ASSIGN(root.siblingIndex,
                        detail::FindSiblingIndex(world,
                                                 world.GetParent(handle).value_or(ecs::kNullEntity),
                                                 handle, "CreateDeleteEntitiesCommand"));
        ordered.push_back(root);
    }
    // Descending positions make inverse restoration valid even when several siblings are absent.
    std::stable_sort(ordered.begin(), ordered.end(), [](const Root& left, const Root& right) {
        return left.siblingIndex > right.siblingIndex;
    });
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    commands.reserve(ordered.size());
    for (const auto& root : ordered) {
        DUCT_TRY_ASSIGN(auto command, DeleteEntityCommand::Create(world, root.id));
        commands.push_back(std::move(command));
    }
    if (commands.size() == 1) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(commands.front()));
    }
    return editor_framework::CompositeCommand::Create("Delete Entities", std::move(commands))
        .Map([](auto command) -> std::unique_ptr<editor_framework::ICommand> { return command; });
}

} // namespace duct::editor_documents
