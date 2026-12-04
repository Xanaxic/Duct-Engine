#include "engine/ui/editor_documents/scene_group_commands.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include <algorithm>

namespace duct::editor_documents {
namespace {

auto InvalidTarget(std::string_view message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::string{message}, ErrorSubsystem::Editor);
}

auto ValidateEntities(const scene::World& world, std::span<const core::SceneEntityId> entities)
    -> Result<void> {
    for (auto entity : entities) {
        if (!world.FindBySceneId(entity))
            return Result<void>::Err(ErrorCode::EntityNotFound, "Layer command entity is missing",
                                     ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto MoveSceneGroupCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "MoveSceneGroupCommand"));
    const auto apply = [&](auto id, auto groups, auto move) -> Result<void> {
        const auto from = std::ranges::find(groups, id, [](const auto& group) { return group.id; });
        if (from == groups.end())
            return InvalidTarget("Group to reorder is missing");
        DUCT_TRY((world->*move)(id, index_));
        before_ = static_cast<std::size_t>(from - groups.begin());
        return Result<void>::Ok();
    };
    if (const auto* layer = std::get_if<scene::SceneLayerId>(&target_))
        return apply(*layer, world->GetLayers(), &scene::World::MoveLayer);
    return apply(std::get<scene::SelectionSetId>(target_), world->GetSelectionSets(),
                 &scene::World::MoveSelectionSet);
}

auto MoveSceneGroupCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "MoveSceneGroupCommand"));
    if (const auto* layer = std::get_if<scene::SceneLayerId>(&target_))
        return world->MoveLayer(*layer, before_);
    return world->MoveSelectionSet(std::get<scene::SelectionSetId>(target_), before_);
}

auto CreateLayerCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateLayerCommand"));
    return world->InsertLayerAt(layer_, world->GetLayers().size());
}

auto CreateLayerCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateLayerCommand"));
    return world->RemoveLayer(layer_.id);
}

auto DeleteLayerCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "DeleteLayerCommand"));
    const auto layers = world->GetLayers();
    const auto* layer = world->FindLayer(id_);
    if (!layer || id_.IsNull())
        return InvalidTarget("Cannot delete this scene layer");
    const auto index = static_cast<std::size_t>(layer - layers.data());
    auto removed = *layer;
    std::vector<core::SceneEntityId> members;
    world->GetWorld().ForEachEntityWith<const scene::SceneId>(
        [&](ecs::EntityHandle, const scene::SceneId& identity) {
            if (world->GetEntityLayer(identity.value) == id_)
                members.push_back(identity.value);
        });
    DUCT_TRY(world->RemoveLayer(id_));
    removed_ = std::move(removed);
    index_ = index;
    members_ = std::move(members);
    return Result<void>::Ok();
}

auto DeleteLayerCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "DeleteLayerCommand"));
    DUCT_TRY(ValidateEntities(*world, members_));
    DUCT_TRY(world->InsertLayerAt(removed_, index_));
    for (auto entity : members_) {
        DUCT_TRY(world->SetEntityLayer(entity, id_));
    }
    return Result<void>::Ok();
}

auto RenameLayerCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "RenameLayerCommand"));
    const auto* layer = world->FindLayer(id_);
    if (!layer)
        return InvalidTarget("Scene layer is missing");
    before_ = layer->name;
    return world->RenameLayer(id_, name_);
}

auto RenameLayerCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "RenameLayerCommand"));
    return world->RenameLayer(id_, before_);
}

auto SetLayerColorCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "SetLayerColorCommand"));
    const auto* layer = world->FindLayer(id_);
    if (!layer)
        return InvalidTarget("Scene layer is missing");
    before_ = layer->colorSrgb;
    return world->SetLayerColor(id_, colorSrgb_);
}

auto SetLayerColorCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "SetLayerColorCommand"));
    return world->SetLayerColor(id_, before_);
}

auto SetLayerFlagsCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "SetLayerFlagsCommand"));
    const auto* layer = world->FindLayer(id_);
    if (!layer)
        return InvalidTarget("Scene layer is missing");
    beforeHidden_ = layer->hidden;
    beforeLocked_ = layer->locked;
    return world->SetLayerFlags(id_, hidden_, locked_);
}

auto SetLayerFlagsCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "SetLayerFlagsCommand"));
    return world->SetLayerFlags(id_, beforeHidden_, beforeLocked_);
}

auto AssignEntitiesLayerCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "AssignEntitiesLayerCommand"));
    DUCT_TRY(ValidateEntities(*world, entities_));
    if (!world->FindLayer(layer_))
        return InvalidTarget("Scene layer is missing");
    before_.clear();
    before_.reserve(entities_.size());
    for (auto entity : entities_)
        before_.push_back(world->GetEntityLayer(entity));
    for (auto entity : entities_) {
        DUCT_TRY(world->SetEntityLayer(entity, layer_));
    }
    return Result<void>::Ok();
}

auto AssignEntitiesLayerCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "AssignEntitiesLayerCommand"));
    DUCT_TRY(ValidateEntities(*world, entities_));
    for (auto layer : before_) {
        if (!world->FindLayer(layer))
            return InvalidTarget("Previous scene layer is missing");
    }
    for (std::size_t i = 0; i < before_.size(); ++i) {
        DUCT_TRY(world->SetEntityLayer(entities_[i], before_[i]));
    }
    return Result<void>::Ok();
}

auto CreateSelectionSetCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateSelectionSetCommand"));
    return world->InsertSelectionSetAt(set_, world->GetSelectionSets().size());
}

auto CreateSelectionSetCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateSelectionSetCommand"));
    return world->RemoveSelectionSet(set_.id);
}

auto DeleteSelectionSetCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "DeleteSelectionSetCommand"));
    const auto sets = world->GetSelectionSets();
    const auto* set = world->FindSelectionSet(id_);
    if (!set)
        return InvalidTarget("Selection set is missing");
    removed_ = *set;
    index_ = static_cast<std::size_t>(set - sets.data());
    return world->RemoveSelectionSet(id_);
}

auto DeleteSelectionSetCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "DeleteSelectionSetCommand"));
    return world->InsertSelectionSetAt(removed_, index_);
}

auto RenameSelectionSetCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "RenameSelectionSetCommand"));
    const auto* set = world->FindSelectionSet(id_);
    if (!set)
        return InvalidTarget("Selection set is missing");
    before_ = set->name;
    return world->RenameSelectionSet(id_, name_);
}

auto RenameSelectionSetCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "RenameSelectionSetCommand"));
    return world->RenameSelectionSet(id_, before_);
}

auto ModifySelectionSetMembersCommand::Apply(editor_framework::ICommandContext& ctx)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "ModifySelectionSetMembersCommand"));
    const auto* set = world->FindSelectionSet(id_);
    if (!set)
        return InvalidTarget("Selection set is missing");
    before_ = set->members;
    return edit_ == SelectionSetMemberEdit::Add ? world->AddSelectionSetMembers(id_, members_)
                                                : world->RemoveSelectionSetMembers(id_, members_);
}

auto ModifySelectionSetMembersCommand::Revert(editor_framework::ICommandContext& ctx)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "ModifySelectionSetMembersCommand"));
    return world->SetSelectionSetMembers(id_, before_);
}

} // namespace duct::editor_documents
