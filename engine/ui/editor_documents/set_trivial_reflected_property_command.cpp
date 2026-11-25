#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/components/light.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/reflected_property_writeback.h"

#include <cstring>
#include <string>
#include <utility>

namespace duct::editor_documents {

namespace {

struct MutableInstance {
    ecs::EntityHandle entity = ecs::EntityHandle::Null();
    void* instance = nullptr;
};

[[nodiscard]] auto IsSupportedEnumSize(std::size_t size) noexcept -> bool {
    return size == 1 || size == 2 || size == 4 || size == 8;
}

[[nodiscard]] auto ValidateTrivialProperty(const core::PropertyInfo& property) -> Result<void> {
    using PT = core::PropertyType;
    switch (property.type) {
    case PT::Bool:
        if (property.size == sizeof(bool)) {
            return Result<void>::Ok();
        }
        break;
    case PT::Int32:
        if (property.size == sizeof(std::int32_t)) {
            return Result<void>::Ok();
        }
        break;
    case PT::Float32:
        if (property.size == sizeof(float)) {
            return Result<void>::Ok();
        }
        break;
    case PT::Float3:
        if (property.size == sizeof(duct::math::float3)) {
            return Result<void>::Ok();
        }
        break;
    case PT::Quat:
        if (property.size == sizeof(math::Quat)) {
            return Result<void>::Ok();
        }
        break;
    case PT::AssetId:
        if (property.size == sizeof(core::AssetId))
            return Result<void>::Ok();
        break;
    case PT::Enum:
        if (IsSupportedEnumSize(property.size)) {
            return Result<void>::Ok();
        }
        break;
    default:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "SetTrivialReflectedPropertyCommand supports only trivial "
                             "Bool/Int32/Float32/Float3/Quat/AssetId/Enum properties",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto
ResolveMutableInstance(scene::World& sceneWorld, const ecs::ComponentEditorRegistry& editors,
                       core::SceneEntityId sceneId, std::uint64_t componentTypeHash)
    -> Result<MutableInstance> {
    auto entity = sceneWorld.FindBySceneId(sceneId);
    if (!entity.has_value()) {
        return Result<MutableInstance>::Err(
            ErrorCode::EntityNotFound,
            "SetTrivialReflectedPropertyCommand: SceneEntityId not found in scene",
            duct::ErrorSubsystem::Editor);
    }

    auto view = editors.GetInstance(sceneWorld.GetWorld(), entity.value(), componentTypeHash);
    if (view.IsErr()) {
        return Result<MutableInstance>::Err(std::move(view).TakeError());
    }

    auto mutableView = view.Unwrap();
    if (!mutableView.IsPresent()) {
        return Result<MutableInstance>::Err(
            ErrorCode::ComponentRequired,
            "SetTrivialReflectedPropertyCommand: target entity does not have component",
            duct::ErrorSubsystem::Editor);
    }

    return Result<MutableInstance>::Ok(
        MutableInstance{.entity = entity.value(), .instance = mutableView.instance});
}

[[nodiscard]] auto CaptureCurrentValue(const core::PropertyInfo& property, const void* instance)
    -> Result<SetTrivialReflectedPropertyCommand::PropertyValue> {
    using Command = SetTrivialReflectedPropertyCommand;
    using PT = core::PropertyType;
    switch (property.type) {
    case PT::Bool: {
        bool value = false;
        if (auto result = property.CopyValue(instance, &value); result.IsErr()) {
            return Result<Command::PropertyValue>::Err(std::move(result).TakeError());
        }
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Int32: {
        std::int32_t value = 0;
        if (auto result = property.CopyValue(instance, &value); result.IsErr()) {
            return Result<Command::PropertyValue>::Err(std::move(result).TakeError());
        }
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Float32: {
        float value = 0.0F;
        if (auto result = property.CopyValue(instance, &value); result.IsErr()) {
            return Result<Command::PropertyValue>::Err(std::move(result).TakeError());
        }
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Float3: {
        duct::math::float3 value{};
        if (auto result = property.CopyValue(instance, &value); result.IsErr()) {
            return Result<Command::PropertyValue>::Err(std::move(result).TakeError());
        }
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Quat: {
        math::Quat value{};
        DUCT_TRY(property.CopyValue(instance, &value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::AssetId: {
        DUCT_TRY_ASSIGN(auto value, property.GetValue<core::AssetId>(instance));
        return Result<Command::PropertyValue>::Ok({.type = property.type, .value = value});
    }
    case PT::Enum: {
        std::uint64_t raw = 0;
        if (auto result = property.CopyValue(instance, &raw); result.IsErr()) {
            return Result<Command::PropertyValue>::Err(std::move(result).TakeError());
        }
        raw = core::CanonicalizeEnumRawValue(raw, property.size);
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .enumSize = property.size, .value = raw});
    }
    default:
        break;
    }
    return Result<Command::PropertyValue>::Err(
        ErrorCode::InvalidData, "Unsupported trivial property type", duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto CaptureInputValue(const core::PropertyInfo& property, const void* input)
    -> Result<SetTrivialReflectedPropertyCommand::PropertyValue> {
    using Command = SetTrivialReflectedPropertyCommand;
    using PT = core::PropertyType;
    switch (property.type) {
    case PT::Bool: {
        bool value = false;
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Int32: {
        std::int32_t value = 0;
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Float32: {
        float value = 0.0F;
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Float3: {
        duct::math::float3 value{};
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::Quat: {
        math::Quat value{};
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .value = value});
    }
    case PT::AssetId: {
        core::AssetId value;
        std::memcpy(&value, input, sizeof(value));
        return Result<Command::PropertyValue>::Ok({.type = property.type, .value = value});
    }
    case PT::Enum: {
        std::uint64_t raw = 0;
        std::memcpy(&raw, input, property.size);
        raw = core::CanonicalizeEnumRawValue(raw, property.size);
        return Result<Command::PropertyValue>::Ok(
            Command::PropertyValue{.type = property.type, .enumSize = property.size, .value = raw});
    }
    default:
        break;
    }
    return Result<Command::PropertyValue>::Err(
        ErrorCode::InvalidData, "Unsupported trivial property type", duct::ErrorSubsystem::Editor);
}

template <typename T>
[[nodiscard]] auto GetStoredValue(const SetTrivialReflectedPropertyCommand::PropertyValue& value)
    -> Result<T> {
    if (const auto* typed = std::get_if<T>(&value.value); typed != nullptr) {
        return Result<T>::Ok(*typed);
    }
    return Result<T>::Err(ErrorCode::InvalidData,
                          "SetTrivialReflectedPropertyCommand: stored value type mismatch",
                          duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ApplyStoredValue(const core::PropertyInfo& property,
                                    const SetTrivialReflectedPropertyCommand::PropertyValue& value,
                                    void* instance, scene::World& sceneWorld,
                                    ecs::EntityHandle entity, std::uint64_t componentTypeHash)
    -> Result<void> {
    using PT = core::PropertyType;
    switch (property.type) {
    case PT::Bool: {
        auto stored = GetStoredValue<bool>(value);
        if (stored.IsErr()) {
            return Result<void>::Err(std::move(stored).TakeError());
        }
        const bool typed = stored.Unwrap();
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::Int32: {
        auto stored = GetStoredValue<std::int32_t>(value);
        if (stored.IsErr()) {
            return Result<void>::Err(std::move(stored).TakeError());
        }
        const std::int32_t typed = stored.Unwrap();
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::Float32: {
        auto stored = GetStoredValue<float>(value);
        if (stored.IsErr()) {
            return Result<void>::Err(std::move(stored).TakeError());
        }
        const float typed = stored.Unwrap();
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::Float3: {
        auto stored = GetStoredValue<duct::math::float3>(value);
        if (stored.IsErr()) {
            return Result<void>::Err(std::move(stored).TakeError());
        }
        const duct::math::float3 typed = stored.Unwrap();
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::Quat: {
        DUCT_TRY_ASSIGN(const auto typed, GetStoredValue<math::Quat>(value));
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::AssetId: {
        DUCT_TRY_ASSIGN(const auto typed, GetStoredValue<core::AssetId>(value));
        return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                              componentTypeHash);
    }
    case PT::Enum: {
        auto stored = GetStoredValue<std::uint64_t>(value);
        if (stored.IsErr()) {
            return Result<void>::Err(std::move(stored).TakeError());
        }
        const std::uint64_t raw = stored.Unwrap();
        switch (value.enumSize) {
        case 1: {
            const auto typed = static_cast<std::uint8_t>(raw);
            return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                                  componentTypeHash);
        }
        case 2: {
            const auto typed = static_cast<std::uint16_t>(raw);
            return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                                  componentTypeHash);
        }
        case 4: {
            const auto typed = static_cast<std::uint32_t>(raw);
            return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                                  componentTypeHash);
        }
        case 8: {
            const auto typed = raw;
            return editor::WriteReflectedProperty(property, instance, &typed, sceneWorld, entity,
                                                  componentTypeHash);
        }
        default:
            break;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetTrivialReflectedPropertyCommand: invalid enum size",
                                 duct::ErrorSubsystem::Editor);
    }
    default:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "SetTrivialReflectedPropertyCommand: unsupported property type",
                             duct::ErrorSubsystem::Editor);
}

} // namespace

SetTrivialReflectedPropertyCommand::SetTrivialReflectedPropertyCommand(
    ConstructionToken, const ecs::ComponentEditorRegistry& editors, core::SceneEntityId sceneId,
    std::uint64_t componentTypeHash, core::PropertyInfo property, PropertyValue oldValue,
    PropertyValue newValue)
    : editors_(&editors), sceneId_(sceneId), componentTypeHash_(componentTypeHash),
      property_(std::move(property)), oldValue_(std::move(oldValue)),
      newValue_(std::move(newValue)) {}

auto SetTrivialReflectedPropertyCommand::Create(scene::World& sceneWorld,
                                                const ecs::ComponentEditorRegistry& editors,
                                                core::SceneEntityId sceneId,
                                                std::uint64_t componentTypeHash,
                                                core::PropertyInfo property, const void* newValue)
    -> Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>> {
    if (sceneId.IsNull()) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData,
            "SetTrivialReflectedPropertyCommand: SceneEntityId must not be null",
            duct::ErrorSubsystem::Editor);
    }
    if (componentTypeHash == 0) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData,
            "SetTrivialReflectedPropertyCommand: component type hash is zero",
            duct::ErrorSubsystem::Editor);
    }
    if (property.size == 0) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetTrivialReflectedPropertyCommand: property size is zero",
            duct::ErrorSubsystem::Editor);
    }
    if (newValue == nullptr) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            ErrorCode::InvalidData, "SetTrivialReflectedPropertyCommand: new value is null",
            duct::ErrorSubsystem::Editor);
    }
    if (auto valid = ValidateTrivialProperty(property); valid.IsErr()) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            std::move(valid).TakeError());
    }

    auto target = ResolveMutableInstance(sceneWorld, editors, sceneId, componentTypeHash);
    if (target.IsErr()) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            std::move(target).TakeError());
    }

    const auto mutableInstance = target.Unwrap();
    auto oldValue = CaptureCurrentValue(property, mutableInstance.instance);
    if (oldValue.IsErr()) {
        return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
            std::move(oldValue).TakeError());
    }

    const bool localLight = componentTypeHash == scene::PointLight::StaticTypeHash() ||
                            componentTypeHash == scene::SpotLight::StaticTypeHash() ||
                            componentTypeHash == scene::RectangleLight::StaticTypeHash();
    if (localLight && property.type == core::PropertyType::Float32 &&
        (property.name == "shadowDepthBias" || property.name == "shadowNormalOffset")) {
        float bias;
        std::memcpy(&bias, newValue, sizeof(bias));
        if (!scene::IsLocalLightShadowBiasValid(bias))
            return Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>::Err(
                ErrorCode::InvalidData, "Local light shadow bias must be finite and in [0, 4]",
                ErrorSubsystem::Editor);
    }

    return CaptureInputValue(property, newValue).Map([&](auto capturedValue) {
        return std::make_unique<SetTrivialReflectedPropertyCommand>(
            ConstructionToken{}, editors, sceneId, componentTypeHash, std::move(property),
            std::move(oldValue).Unwrap(), std::move(capturedValue));
    });
}

auto SetTrivialReflectedPropertyCommand::Apply(editor_framework::ICommandContext& ctx)
    -> Result<void> {
    auto* sceneCtx = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneCtx == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetTrivialReflectedPropertyCommand: context is not SceneCommandContext",
            duct::ErrorSubsystem::Editor);
    }
    auto target =
        ResolveMutableInstance(sceneCtx->World(), *editors_, sceneId_, componentTypeHash_);
    if (target.IsErr()) {
        return Result<void>::Err(std::move(target).TakeError());
    }
    const auto mutableInstance = target.Unwrap();
    return ApplyStoredValue(property_, newValue_, mutableInstance.instance, sceneCtx->World(),
                            mutableInstance.entity, componentTypeHash_);
}

auto SetTrivialReflectedPropertyCommand::Revert(editor_framework::ICommandContext& ctx)
    -> Result<void> {
    auto* sceneCtx = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneCtx == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetTrivialReflectedPropertyCommand: context is not SceneCommandContext",
            duct::ErrorSubsystem::Editor);
    }
    auto target =
        ResolveMutableInstance(sceneCtx->World(), *editors_, sceneId_, componentTypeHash_);
    if (target.IsErr()) {
        return Result<void>::Err(std::move(target).TakeError());
    }
    const auto mutableInstance = target.Unwrap();
    return ApplyStoredValue(property_, oldValue_, mutableInstance.instance, sceneCtx->World(),
                            mutableInstance.entity, componentTypeHash_);
}

auto SetTrivialReflectedPropertyCommand::MergeWith(const editor_framework::ICommand& other)
    -> bool {
    const auto* rhs = dynamic_cast<const SetTrivialReflectedPropertyCommand*>(&other);
    if (rhs == nullptr) {
        return false;
    }
    if (rhs->sceneId_ != sceneId_ || rhs->componentTypeHash_ != componentTypeHash_ ||
        rhs->property_.name != property_.name || rhs->property_.size != property_.size ||
        rhs->property_.type != property_.type || rhs->property_.enumHash != property_.enumHash) {
        return false;
    }

    newValue_ = rhs->newValue_;
    return true;
}

auto SetTrivialReflectedPropertyCommand::Label() const -> std::string_view {
    return "Set Trivial Reflected Property";
}

auto SetTrivialReflectedPropertyCommand::WritesDistinctValue() const noexcept -> bool {
    return oldValue_ != newValue_;
}

} // namespace duct::editor_documents
