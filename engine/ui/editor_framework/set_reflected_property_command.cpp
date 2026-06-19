#include "engine/ui/editor_framework/set_reflected_property_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/reflected_property_writeback.h"

#include <cstring>
#include <string>
#include <utility>

namespace duct::editor_framework {

namespace {

struct MutableInstance {
    ecs::EntityHandle entity = ecs::EntityHandle::Null();
    void* instance = nullptr;
};

[[nodiscard]] auto ResolveMutableInstance(scene::SceneWorld& sceneWorld,
                                          const ecs::ComponentEditorRegistry& editors,
                                          core::SceneEntityId sceneId,
                                          std::uint64_t componentTypeHash)
    -> Result<MutableInstance> {
    auto entity = sceneWorld.FindBySceneId(sceneId);
    if (!entity.has_value()) {
        return Result<MutableInstance>::Err(
            ErrorCode::EntityNotFound,
            "SetReflectedPropertyCommand: SceneEntityId not found in scene");
    }

    auto view = editors.GetInstance(sceneWorld.GetWorld(), entity.value(), componentTypeHash);
    if (view.IsErr()) {
        return Result<MutableInstance>::Err(view.GetError(), std::string(view.GetMessage()));
    }

    auto mutableView = view.Unwrap();
    if (!mutableView.IsPresent()) {
        return Result<MutableInstance>::Err(
            ErrorCode::ComponentRequired,
            "SetReflectedPropertyCommand: target entity does not have component");
    }

    return Result<MutableInstance>::Ok(
        MutableInstance{.entity = entity.value(), .instance = mutableView.instance});
}

} // namespace

SetReflectedPropertyCommand::SetReflectedPropertyCommand(
    const ecs::ComponentEditorRegistry& editors, core::SceneEntityId sceneId,
    std::uint64_t componentTypeHash, core::PropertyInfo property, std::vector<std::byte> oldValue,
    std::vector<std::byte> newValue)
    : editors_(&editors), sceneId_(sceneId), componentTypeHash_(componentTypeHash),
      property_(std::move(property)), oldValue_(std::move(oldValue)),
      newValue_(std::move(newValue)) {}

auto SetReflectedPropertyCommand::Create(scene::SceneWorld& sceneWorld,
                                         const ecs::ComponentEditorRegistry& editors,
                                         core::SceneEntityId sceneId,
                                         std::uint64_t componentTypeHash,
                                         core::PropertyInfo property, const void* newValue)
    -> Result<std::unique_ptr<SetReflectedPropertyCommand>> {
    if (sceneId.IsNull()) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetReflectedPropertyCommand: SceneEntityId must not be null");
    }
    if (componentTypeHash == 0) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetReflectedPropertyCommand: component type hash is zero");
    }
    if (property.size == 0) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetReflectedPropertyCommand: property size is zero");
    }
    if (newValue == nullptr) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetReflectedPropertyCommand: new value is null");
    }

    auto target = ResolveMutableInstance(sceneWorld, editors, sceneId, componentTypeHash);
    if (target.IsErr()) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            target.GetError(), std::string(target.GetMessage()));
    }

    const auto mutableInstance = target.Unwrap();
    std::vector<std::byte> oldBytes(property.size);
    if (auto result = property.CopyValue(mutableInstance.instance, oldBytes.data());
        result.IsErr()) {
        return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Err(
            result.GetError(), std::string(result.GetMessage()));
    }

    std::vector<std::byte> newBytes(property.size);
    std::memcpy(newBytes.data(), newValue, property.size);

    return Result<std::unique_ptr<SetReflectedPropertyCommand>>::Ok(
        std::unique_ptr<SetReflectedPropertyCommand>(new SetReflectedPropertyCommand(
            editors, sceneId, componentTypeHash, std::move(property), std::move(oldBytes),
            std::move(newBytes))));
}

auto SetReflectedPropertyCommand::Apply(scene::SceneWorld& sceneWorld) -> Result<void> {
    auto target = ResolveMutableInstance(sceneWorld, *editors_, sceneId_, componentTypeHash_);
    if (target.IsErr()) {
        return Result<void>::Err(target.GetError(), std::string(target.GetMessage()));
    }
    const auto mutableInstance = target.Unwrap();
    return editor::WriteReflectedProperty(property_, mutableInstance.instance, newValue_.data(),
                                          sceneWorld, mutableInstance.entity, componentTypeHash_);
}

auto SetReflectedPropertyCommand::Revert(scene::SceneWorld& sceneWorld) -> Result<void> {
    auto target = ResolveMutableInstance(sceneWorld, *editors_, sceneId_, componentTypeHash_);
    if (target.IsErr()) {
        return Result<void>::Err(target.GetError(), std::string(target.GetMessage()));
    }
    const auto mutableInstance = target.Unwrap();
    return editor::WriteReflectedProperty(property_, mutableInstance.instance, oldValue_.data(),
                                          sceneWorld, mutableInstance.entity, componentTypeHash_);
}

auto SetReflectedPropertyCommand::MergeWith(const IEditorCommand& other) -> bool {
    const auto* rhs = dynamic_cast<const SetReflectedPropertyCommand*>(&other);
    if (rhs == nullptr) {
        return false;
    }
    if (rhs->sceneId_ != sceneId_ || rhs->componentTypeHash_ != componentTypeHash_ ||
        rhs->property_.name != property_.name || rhs->property_.size != property_.size) {
        return false;
    }

    newValue_ = rhs->newValue_;
    return true;
}

auto SetReflectedPropertyCommand::Label() const -> std::string_view {
    return "Set Reflected Property";
}

} // namespace duct::editor_framework
