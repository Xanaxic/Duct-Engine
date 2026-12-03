#include "engine/ui/editor_documents/create_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include <string>
#include <utility>

namespace duct::editor_documents {

CreateEntityCommand::CreateEntityCommand(std::optional<core::SceneEntityId> parentId,
                                         std::string initialName)
    : entityId_(core::GenerateSceneEntityIdV4()), parentId_(parentId),
      initialName_(std::move(initialName)) {}

auto CreateEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    auto worldResult = detail::ResolveSceneWorld(ctx, "CreateEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    std::optional<ecs::EntityHandle> parent;
    if (parentId_.has_value()) {
        parent = world.FindBySceneId(*parentId_);
        if (!parent.has_value()) {
            return Result<void>::Err(
                ErrorCode::EntityNotFound,
                "CreateEntityCommand: parent SceneEntityId not found in SceneWorld",
                duct::ErrorSubsystem::Editor);
        }
    }

    auto created = world.CreateEntityWithId(entityId_);
    if (created.IsErr()) {
        return duct::PropagateError(std::move(created).TakeError(),
                                    "CreateEntityCommand: create entity");
    }
    const ecs::EntityHandle entity = created.Unwrap();

    if (!initialName_.empty()) {
        auto named = world.SetName(entity, initialName_);
        if (named.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(named).TakeError().WithContext("CreateEntityCommand: set initial name"));
        }
    }

    if (parent.has_value()) {
        auto parented = world.SetParent(entity, *parent);
        if (parented.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(parented).TakeError().WithContext("CreateEntityCommand: set parent"));
        }
    }

    return Result<void>::Ok();
}

auto CreateEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateEntityCommand");
}

auto CreateEntityCommand::Label() const -> std::string_view {
    return "Create Entity";
}

CreateDirectionalLightCommand::CreateDirectionalLightCommand(math::float3 position)
    : entityId_(core::GenerateSceneEntityIdV4()) {
    transform_.position = position;
    transform_.rotation = math::TryFromToRotation({0, 0, 1}, {0, -1, 0}).Unwrap();
}

auto CreateDirectionalLightCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateDirectionalLightCommand"));
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    if (auto named = world->SetName(entity, "Directional Light"); named.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(named).TakeError());
    }
    if (auto posed = world->SetTransform(entity, transform_); posed.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(posed).TakeError());
    }
    if (auto added = world->GetWorld().AddComponent<scene::DirectionalLight>(entity);
        added.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(added).TakeError());
    }
    return Result<void>::Ok();
}

auto CreateDirectionalLightCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateDirectionalLightCommand");
}

auto CreateDirectionalLightCommand::Label() const -> std::string_view {
    return "Create Directional Light";
}

CreateLocalLightCommand::CreateLocalLightCommand(LocalLightKind kind, scene::Transform transform)
    : entityId_(core::GenerateSceneEntityIdV4()), kind_(kind), transform_(transform) {}

auto CreateLocalLightCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateLocalLightCommand"));
    const bool spot = kind_ == LocalLightKind::Spot;
    if (initialName_.empty()) {
        std::unordered_set<std::string> names;
        world->GetWorld().ForEachEntityWith<const scene::Name>(
            [&](auto, const auto& name) { names.insert(name.value); });
        const auto* name = kind_ == LocalLightKind::Rectangle ? "Rectangle Light"
                           : spot                             ? "Spot Light"
                                                              : "Point Light";
        initialName_ = detail::ClaimUniqueSceneName(name, names);
    }
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    const auto initialize = [&]() -> Result<void> {
        DUCT_TRY(world->SetName(entity, initialName_));
        DUCT_TRY(world->SetTransform(entity, transform_));
        if (kind_ == LocalLightKind::Rectangle) {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto light,
                            world->GetWorld().AddComponent<scene::RectangleLight>(entity));
        } else if (spot) {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto light,
                            world->GetWorld().AddComponent<scene::SpotLight>(
                                entity, scene::SpotLight{.intensity = kDefaultLocalLightCandela}));
        } else {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto light,
                            world->GetWorld().AddComponent<scene::PointLight>(
                                entity, scene::PointLight{.intensity = kDefaultLocalLightCandela}));
        }
        return Result<void>::Ok();
    };
    if (auto result = initialize(); result.IsErr())
        return detail::RollbackCreatedEntity(*world, entity, std::move(result).TakeError());
    return Result<void>::Ok();
}

auto CreateLocalLightCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateLocalLightCommand");
}

auto CreateLocalLightCommand::Label() const -> std::string_view {
    if (kind_ == LocalLightKind::Rectangle)
        return "Create Rectangle Light";
    return kind_ == LocalLightKind::Spot ? "Create Spot Light" : "Create Point Light";
}

CreateReflectionProbeCommand::CreateReflectionProbeCommand()
    : entityId_(core::GenerateSceneEntityIdV4()) {
    transform_.scale = {10, 10, 10};
}

auto CreateReflectionProbeCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateReflectionProbeCommand"));
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    if (initialName_.empty()) {
        std::unordered_set<std::string> names;
        world->GetWorld().ForEachEntityWith<const scene::Name>(
            [&](auto, const auto& name) { names.insert(name.value); });
        initialName_ = detail::ClaimUniqueSceneName("Reflection Probe", names);
    }
    if (auto named = world->SetName(entity, initialName_); named.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(named).TakeError());
    }
    if (auto posed = world->SetTransform(entity, transform_); posed.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(posed).TakeError());
    }
    if (auto added = world->GetWorld().AddComponent<scene::ReflectionProbe>(entity);
        added.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(added).TakeError());
    }
    return Result<void>::Ok();
}

auto CreateReflectionProbeCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateReflectionProbeCommand");
}

auto CreateReflectionProbeCommand::Label() const -> std::string_view {
    return "Create Reflection Probe";
}

CreateIrradianceVolumeCommand::CreateIrradianceVolumeCommand()
    : entityId_(core::GenerateSceneEntityIdV4()) {}

auto CreateIrradianceVolumeCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateIrradianceVolumeCommand"));
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    if (initialName_.empty()) {
        std::unordered_set<std::string> names;
        world->GetWorld().ForEachEntityWith<const scene::Name>(
            [&](auto, const auto& name) { names.insert(name.value); });
        initialName_ = detail::ClaimUniqueSceneName("Irradiance Volume", names);
    }
    if (auto named = world->SetName(entity, initialName_); named.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(named).TakeError());
    }
    if (auto posed = world->SetTransform(entity, scene::Transform{.scale = {10, 4, 10}});
        posed.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(posed).TakeError());
    }
    if (auto added = world->GetWorld().AddComponent<scene::IrradianceVolume>(entity);
        added.IsErr()) {
        return detail::RollbackCreatedEntity(*world, entity, std::move(added).TakeError());
    }
    return Result<void>::Ok();
}

auto CreateIrradianceVolumeCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateIrradianceVolumeCommand");
}

auto CreateIrradianceVolumeCommand::Label() const -> std::string_view {
    return "Create Irradiance Volume";
}

CreateEnvironmentCommand::CreateEnvironmentCommand() : entityId_(core::GenerateSceneEntityIdV4()) {}

auto CreateEnvironmentCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateEnvironmentCommand"));
    scene::EnvironmentComponent environment;
    environment.skyMode = scene::SkyMode::Physical;
    // The renderer accepts exactly one active environment. Creating another must not disable
    // the sky already in use.
    world->GetWorld().ForEachEntityWith<const scene::EnvironmentComponent>(
        [&](auto, const auto& existing) { environment.isActive &= !existing.isActive; });
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    const auto initialize = [&]() -> Result<void> {
        DUCT_TRY(world->SetName(entity, "Environment"));
        DUCT_TRY(world->SetTransform(entity, {}));
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto added,
            world->GetWorld().AddComponent<scene::EnvironmentComponent>(entity, environment));
        return Result<void>::Ok();
    };
    auto initialized = initialize();
    if (initialized.IsErr())
        return detail::RollbackCreatedEntity(*world, entity, std::move(initialized).TakeError());
    return Result<void>::Ok();
}

auto CreateEnvironmentCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateEnvironmentCommand");
}

auto CreateEnvironmentCommand::Label() const -> std::string_view {
    return "Create Environment";
}

CreateOceanCommand::CreateOceanCommand() : entityId_(core::GenerateSceneEntityIdV4()) {}

auto CreateOceanCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto world, detail::ResolveSceneWorld(ctx, "CreateOceanCommand"));
    scene::OceanComponent ocean;
    // Leave the existing unique active surface in use when creating another Ocean.
    world->GetWorld().ForEachEntityWith<const scene::OceanComponent>(
        [&](auto, const auto& existing) { ocean.isActive &= !existing.isActive; });
    DUCT_TRY_ASSIGN(auto entity, world->CreateEntityWithId(entityId_));
    const auto initialize = [&]() -> Result<void> {
        DUCT_TRY(world->SetName(entity, "Ocean"));
        DUCT_TRY(world->SetTransform(entity, {}));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto added,
                        world->GetWorld().AddComponent<scene::OceanComponent>(entity, ocean));
        return Result<void>::Ok();
    };
    auto initialized = initialize();
    if (initialized.IsErr())
        return detail::RollbackCreatedEntity(*world, entity, std::move(initialized).TakeError());
    return Result<void>::Ok();
}

auto CreateOceanCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateOceanCommand");
}

auto CreateOceanCommand::Label() const -> std::string_view {
    return "Create Ocean";
}

} // namespace duct::editor_documents
