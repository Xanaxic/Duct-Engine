#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor_documents::detail {

auto ClaimUniqueSceneName(std::string name, std::unordered_set<std::string>& names) -> std::string {
    if (name.empty() || names.insert(name).second) {
        return name;
    }
    constexpr std::size_t kSuffixLength = 4;
    if (name.size() >= kSuffixLength && name[name.size() - kSuffixLength] == '.' &&
        std::ranges::all_of(name.substr(name.size() - 3),
                            [](char c) { return c >= '0' && c <= '9'; })) {
        name.resize(name.size() - kSuffixLength);
    }
    for (std::size_t number = 1;; ++number) {
        auto digits = std::to_string(number);
        constexpr std::size_t kMinimumDigits = 3;
        if (digits.size() < kMinimumDigits) {
            digits.insert(0, kMinimumDigits - digits.size(), '0');
        }
        auto candidate = name + '.' + digits;
        if (names.insert(candidate).second) {
            return candidate;
        }
    }
}

auto ResolveSceneWorld(editor_framework::ICommandContext& ctx, std::string_view commandName)
    -> Result<scene::World*> {
    auto* sceneContext = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneContext == nullptr) {
        return Result<scene::World*>::Err(ErrorCode::ComponentTypeMismatch,
                                          std::string(commandName) +
                                              ": expected SceneCommandContext",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<scene::World*>::Ok(&sceneContext->World());
}

auto FindSiblingIndex(const scene::World& world, ecs::EntityHandle parent, ecs::EntityHandle child,
                      std::string_view commandName) -> Result<std::size_t> {
    const auto children = parent.IsNull() ? world.GetRootEntities() : world.GetChildren(parent);
    const auto found = std::find(children.begin(), children.end(), child);
    if (found == children.end()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        std::string(commandName) +
                                            ": Parent/Children hierarchy is inconsistent",
                                        duct::ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(
        static_cast<std::size_t>(std::distance(children.begin(), found)));
}

auto RollbackCreatedEntity(scene::World& world, ecs::EntityHandle entity, Error error)
    -> Result<void> {
    auto rollback = world.DestroyEntity(entity);
    if (rollback.IsErr()) {
        error = std::move(error).WithRelated(std::move(rollback).TakeError());
    }
    return Result<void>::Err(std::move(error));
}

auto RevertCreatedEntity(editor_framework::ICommandContext& ctx, core::SceneEntityId entityId,
                         std::string_view commandName) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, commandName);
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto entity = world.FindBySceneId(entityId);
    if (!entity.has_value()) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 std::string(commandName) +
                                     ": created SceneEntityId not found during revert",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!world.GetChildren(*entity).empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(commandName) +
                                     ": refusing to revert while the created entity owns children",
                                 duct::ErrorSubsystem::Editor);
    }

    auto destroyed = world.DestroyEntity(*entity);
    if (destroyed.IsErr()) {
        return duct::PropagateError(std::move(destroyed).TakeError(),
                                    std::string(commandName) + ": destroy entity");
    }
    return Result<void>::Ok();
}

} // namespace duct::editor_documents::detail
