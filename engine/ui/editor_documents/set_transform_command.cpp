#include "engine/ui/editor_documents/set_transform_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include "engine/core/error/result_macros.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_utils.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"
#include "engine/ui/editor_framework/editor_composite_command.h"

#include <string>

namespace duct::editor_documents {

SetTransformCommand::SetTransformCommand(core::SceneEntityId entityId, scene::Transform before,
                                         scene::Transform after)
    : entityId_(entityId), before_(before), after_(after) {}

auto SetTransformCommand::WriteTransform(editor_framework::ICommandContext& ctx,
                                         const scene::Transform& transform) -> Result<void> {
    auto* sceneCtx = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneCtx == nullptr) {
        return Result<void>::Err(ErrorCode::ComponentTypeMismatch,
                                 "SetTransformCommand: expected SceneCommandContext but received a "
                                 "different command context (DocumentType=" +
                                     std::to_string(static_cast<int>(ctx.DocumentType())) + ")",
                                 duct::ErrorSubsystem::Editor);
    }

    scene::World& world = sceneCtx->World();

    // Resolve EntityHandle from persistent SceneEntityId.
    auto handleOpt = world.FindBySceneId(entityId_);
    if (!handleOpt.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "SetTransformCommand: entity with SceneEntityId not found in SceneWorld — "
            "the entity may have been destroyed after this command was created",
            duct::ErrorSubsystem::Editor);
    }

    // SetTransform marks the entity dirty so ComputeWorldTransforms runs next frame.
    auto setResult = world.SetTransform(*handleOpt, transform);
    if (setResult.IsErr()) {
        return duct::PropagateError(std::move(setResult).TakeError(),
                                    "SetTransformCommand: SetTransform failed");
    }

    return Result<void>::Ok();
}

auto SetTransformCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteTransform(ctx, after_);
}

auto SetTransformCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteTransform(ctx, before_);
}

auto SetTransformCommand::Label() const -> std::string_view {
    return "Set Transform";
}

auto CaptureTransformTargets(scene::World& world, std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<TransformTarget>> {
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    scene::ComputeWorldTransforms(world.GetWorld()).OnUpdate();
    std::vector<TransformTarget> targets;
    for (const auto id : roots) {
        const auto handle = *world.FindBySceneId(id);
        const auto* local = world.GetWorld().TryGetComponent<scene::Transform>(handle);
        const auto* resolved = world.GetWorld().TryGetComponent<scene::LocalToWorld>(handle);
        if (local == nullptr || resolved == nullptr) {
            return Result<std::vector<TransformTarget>>::Err(ErrorCode::ComponentTypeNotFound,
                                                             "Transform target has no transform",
                                                             ErrorSubsystem::Editor);
        }
        auto parentWorld = math::float4x4::Identity();
        if (const auto parent = world.GetParent(handle); parent.has_value()) {
            const auto* matrix = world.GetWorld().TryGetComponent<scene::LocalToWorld>(*parent);
            if (matrix == nullptr) {
                return Result<std::vector<TransformTarget>>::Err(
                    ErrorCode::ComponentTypeNotFound, "Transform parent has no world matrix",
                    ErrorSubsystem::Editor);
            }
            parentWorld = matrix->matrix;
        }
        targets.push_back({id, *local, resolved->matrix, parentWorld});
    }
    return Result<std::vector<TransformTarget>>::Ok(std::move(targets));
}

auto TransformChangesFromWorldDelta(std::span<const TransformTarget> targets,
                                    const math::float4x4& delta, math::float3 pivot,
                                    bool individual) -> Result<std::vector<TransformChange>> {
    std::vector<TransformChange> changes;
    for (const auto& target : targets) {
        auto appliedDelta = delta;
        if (individual) {
            const math::float3 origin{target.beforeWorld.m[3][0], target.beforeWorld.m[3][1],
                                      target.beforeWorld.m[3][2]};
            const auto moved = delta * math::float4{pivot.x, pivot.y, pivot.z, 1.0F};
            const math::float3 movement{moved.x - pivot.x, moved.y - pivot.y, moved.z - pivot.z};
            appliedDelta.m[3][0] = 0.0F;
            appliedDelta.m[3][1] = 0.0F;
            appliedDelta.m[3][2] = 0.0F;
            appliedDelta =
                math::float4x4::TRS(origin + movement, math::Quat::Identity(), {1, 1, 1}) *
                appliedDelta * math::float4x4::TRS(-origin, math::Quat::Identity(), {1, 1, 1});
        }
        DUCT_TRY_ASSIGN(auto after, scene::DecomposeWorldMatrixToLocal(
                                        appliedDelta * target.beforeWorld, target.parentWorld));
        changes.push_back({target.id, target.beforeLocal, after});
    }
    return Result<std::vector<TransformChange>>::Ok(std::move(changes));
}

auto CreateSetTransformsCommand(std::span<const TransformChange> changes)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    for (const auto& change : changes) {
        commands.push_back(
            std::make_unique<SetTransformCommand>(change.id, change.before, change.after));
    }
    if (commands.empty()) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(nullptr);
    }
    if (commands.size() == 1) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(commands.front()));
    }
    return editor_framework::CompositeCommand::Create("Transform Entities", std::move(commands))
        .Map([](auto command) -> std::unique_ptr<editor_framework::ICommand> { return command; });
}

auto CreateResetTransformsCommand(scene::World& world,
                                  std::span<const core::SceneEntityId> selected,
                                  ResetTransformComponent component)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    std::vector<TransformChange> changes;
    for (const auto id : selected) {
        const auto handle = world.FindBySceneId(id);
        const auto* local = handle.has_value()
                                ? world.GetWorld().TryGetComponent<scene::Transform>(*handle)
                                : nullptr;
        if (local == nullptr) {
            return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
                ErrorCode::EntityNotFound, "Reset transform target is unavailable",
                ErrorSubsystem::Editor);
        }
        auto after = *local;
        bool unchanged = false;
        switch (component) {
        case ResetTransformComponent::Position:
            unchanged = local->position == math::float3{};
            after.position = {};
            break;
        case ResetTransformComponent::Rotation:
            unchanged = local->rotation == math::Quat::Identity();
            after.rotation = math::Quat::Identity();
            break;
        case ResetTransformComponent::Scale:
            unchanged = local->scale == math::float3{1.0F, 1.0F, 1.0F};
            after.scale = {1.0F, 1.0F, 1.0F};
            break;
        }
        if (!unchanged) {
            changes.push_back({id, *local, after});
        }
    }
    return CreateSetTransformsCommand(changes);
}

} // namespace duct::editor_documents
