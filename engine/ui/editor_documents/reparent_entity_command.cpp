#include "engine/ui/editor_documents/reparent_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor_documents {

namespace {

[[nodiscard]] auto ResolveSceneWorld(editor_framework::ICommandContext& ctx)
    -> Result<scene::World*> {
    auto* sceneContext = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneContext == nullptr) {
        return Result<scene::World*>::Err(ErrorCode::ComponentTypeMismatch,
                                          "ReparentEntityCommand: expected SceneCommandContext",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<scene::World*>::Ok(&sceneContext->World());
}

[[nodiscard]] auto FindSiblingIndex(const scene::World& world, ecs::EntityHandle parent,
                                    ecs::EntityHandle child) -> Result<std::size_t> {
    const auto children = world.GetChildren(parent);
    const auto found = std::find(children.begin(), children.end(), child);
    if (found == children.end()) {
        return Result<std::size_t>::Err(
            ErrorCode::InvalidData,
            "ReparentEntityCommand: Parent/Children hierarchy is inconsistent",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(
        static_cast<std::size_t>(std::distance(children.begin(), found)));
}

} // namespace

ReparentEntityCommand::ReparentEntityCommand(ConstructionToken, core::SceneEntityId childId,
                                             std::optional<core::SceneEntityId> beforeParentId,
                                             std::optional<core::SceneEntityId> afterParentId,
                                             std::optional<std::size_t> beforeSiblingIndex,
                                             std::optional<std::size_t> afterSiblingIndex)
    : childId_(childId), beforeParentId_(beforeParentId), afterParentId_(afterParentId),
      beforeSiblingIndex_(beforeSiblingIndex), afterSiblingIndex_(afterSiblingIndex) {}

auto ReparentEntityCommand::Create(scene::World& world, core::SceneEntityId childId,
                                   std::optional<core::SceneEntityId> afterParentId)
    -> Result<std::unique_ptr<ReparentEntityCommand>> {
    auto child = world.FindBySceneId(childId);
    if (!child.has_value()) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: child SceneEntityId not found in SceneWorld",
            duct::ErrorSubsystem::Editor);
    }

    std::optional<core::SceneEntityId> beforeParentId;
    std::optional<std::size_t> beforeSiblingIndex;
    const auto beforeParent = world.GetParent(*child);
    if (beforeParent.has_value()) {
        beforeParentId = world.GetSceneId(*beforeParent);
        if (!beforeParentId.has_value()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::InvalidData,
                "ReparentEntityCommand: current parent has no persistent SceneEntityId",
                duct::ErrorSubsystem::Editor);
        }
        auto index = FindSiblingIndex(world, *beforeParent, *child);
        if (index.IsErr()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                std::move(index).TakeError());
        }
        beforeSiblingIndex = index.Unwrap();
    }

    if (beforeParentId == afterParentId) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::InvalidData, "ReparentEntityCommand: requested parent is already active",
            duct::ErrorSubsystem::Editor);
    }

    std::optional<std::size_t> afterSiblingIndex;
    if (afterParentId.has_value()) {
        auto afterParent = world.FindBySceneId(*afterParentId);
        if (!afterParent.has_value()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::EntityNotFound,
                "ReparentEntityCommand: destination parent SceneEntityId not found in SceneWorld",
                duct::ErrorSubsystem::Editor);
        }
        afterSiblingIndex = world.GetChildren(*afterParent).size();
    }

    auto command = std::make_unique<ReparentEntityCommand>(ConstructionToken{}, childId,
                                                           beforeParentId, afterParentId,
                                                           beforeSiblingIndex, afterSiblingIndex);
    return Result<std::unique_ptr<ReparentEntityCommand>>::Ok(std::move(command));
}

auto ReparentEntityCommand::WriteParent(editor_framework::ICommandContext& ctx,
                                        const std::optional<core::SceneEntityId>& parentId,
                                        const std::optional<std::size_t>& siblingIndex)
    -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx);
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto child = world.FindBySceneId(childId_);
    if (!child.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: child SceneEntityId not found during apply/revert",
            duct::ErrorSubsystem::Editor);
    }

    if (!parentId.has_value()) {
        if (siblingIndex.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "ReparentEntityCommand: root parent state must not have a sibling index",
                duct::ErrorSubsystem::Editor);
        }
        return world.ClearParent(*child);
    }

    if (!siblingIndex.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ReparentEntityCommand: parented state requires a sibling index",
                                 duct::ErrorSubsystem::Editor);
    }

    auto parent = world.FindBySceneId(*parentId);
    if (!parent.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: parent SceneEntityId not found during apply/revert",
            duct::ErrorSubsystem::Editor);
    }

    return world.SetParentAt(*child, *parent, *siblingIndex);
}

auto ReparentEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteParent(ctx, afterParentId_, afterSiblingIndex_);
}

auto ReparentEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteParent(ctx, beforeParentId_, beforeSiblingIndex_);
}

auto ReparentEntityCommand::Label() const -> std::string_view {
    return "Reparent Entity";
}

} // namespace duct::editor_documents
