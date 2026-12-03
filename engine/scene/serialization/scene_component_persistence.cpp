#include "engine/scene/serialization/scene_component_persistence.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_registry.h"

#include <unordered_map>
#include <utility>

#include <vector>

namespace duct::scene {

namespace {

using EntryTable = std::unordered_map<std::uint64_t, ComponentPersistenceEntry>;

auto EntryTableInstance() -> EntryTable& {
    static EntryTable table;
    return table;
}

template <typename T>
auto HasComponentImpl(const duct::ecs::World& world, duct::ecs::EntityHandle entity) -> bool {
    return world.HasComponent<T>(entity);
}

template <typename T>
auto WritePayloadImpl(const duct::ecs::World& world, duct::ecs::EntityHandle entity,
                      duct::core::TypeRegistry& registry, std::vector<std::byte>& outPayload)
    -> duct::Result<void> {
    auto* component = world.TryGetComponent<T>(entity);
    if (component == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "Scene persistable component missing during save",
                                       duct::ErrorSubsystem::Serialization);
    }

    serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    if (auto written = writer.WriteObject(component, T::StaticTypeHash()); written.IsErr()) {
        return duct::Result<void>::Err(std::move(written).TakeError());
    }
    auto bytes = writer.EndDocument();
    if (bytes.IsErr()) {
        return duct::Result<void>::Err(std::move(bytes).TakeError());
    }
    outPayload = std::move(bytes).Unwrap();
    return duct::Result<void>::Ok();
}

template <typename T>
auto ReadPayloadImpl(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                     duct::core::TypeRegistry& registry, std::span<const std::byte> payload)
    -> duct::Result<void> {
    serial::BinaryReader reader(registry);
    if (auto begun = reader.BeginDocument(payload); begun.IsErr()) {
        return duct::Result<void>::Err(std::move(begun).TakeError());
    }
    if (auto checksum = reader.ValidateChecksum(); checksum.IsErr()) {
        return duct::Result<void>::Err(std::move(checksum).TakeError());
    }
    if (reader.GetObjectCount() != 1) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene component payload must contain exactly one object",
                                       duct::ErrorSubsystem::Serialization);
    }

    T component{};
    if (auto read = reader.ReadObject(&component, T::StaticTypeHash()); read.IsErr()) {
        return duct::Result<void>::Err(std::move(read).TakeError());
    }
    if (!reader.HasReadAllObjects()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene component payload contains unread data",
                                       duct::ErrorSubsystem::Serialization);
    }

    // Transform already exists on scene entities; overwrite it in place.
    // Optional persistables are added.
    if (auto* existing = world.TryGetComponent<T>(entity); existing != nullptr) {
        *existing = std::move(component);
        return duct::Result<void>::Ok();
    }
    if (auto added = world.AddComponent<T>(entity, std::move(component)); added.IsErr()) {
        return duct::Result<void>::Err(std::move(added).TakeError());
    }
    return duct::Result<void>::Ok();
}

template <typename T> auto MakeEntry() -> ComponentPersistenceEntry {
    return ComponentPersistenceEntry{
        .typeHash = T::StaticTypeHash(),
        .schemaVersion = 0,
        .persistence = ComponentPersistence::Persistable,
        .has = &HasComponentImpl<T>,
        .writePayload = &WritePayloadImpl<T>,
        .readPayload = &ReadPayloadImpl<T>,
    };
}

} // namespace

auto ReadEnvironmentSchema5(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                            duct::core::TypeRegistry& registry, std::span<const std::byte> payload)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto current,
                    registry.GetComponentType(EnvironmentComponent::StaticTypeHash()));
    DUCT_TRY_ASSIGN(auto exposure, registry.GetEnumType("duct::scene::ExposureMode"));
    auto descriptor = current.get();
    descriptor.schemaVersion = 5;
    std::erase_if(descriptor.properties,
                  [](const auto& property) { return property.version >= 7; });
    // A v5 Environment ends with one enum byte. Consume it without publishing a scene property.
    descriptor.properties.push_back({
        .name = "antiAliasing",
        .size = sizeof(std::uint8_t),
        .type = core::PropertyType::Uint8,
        .version = 5,
        .access = {
            .kind = core::PropertyAccessKind::Callback,
            .getter =
                [](const void*, void* value) {
                    *static_cast<std::uint8_t*>(value) = 0;
                    return Result<void>::Ok();
                },
            .setter = [](void*, const void*) { return Result<void>::Ok(); },
        },
    });
    core::TypeRegistry wireTypes;
    DUCT_TRY(wireTypes.RegisterEnum(exposure.get()));
    DUCT_TRY(wireTypes.RegisterComponent(std::move(descriptor)));
    return ReadPayloadImpl<EnvironmentComponent>(world, entity, wireTypes, payload);
}

auto ReadIrradianceVolumeSchema1(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                                 duct::core::TypeRegistry& registry,
                                 std::span<const std::byte> payload) -> duct::Result<void> {
    // The released scalar writer had spacing + AssetId. The version-2 property keeps its
    // initialized (1,1,1) default when BinaryReader reads that schema-1 object.
    auto scalar = ReadPayloadImpl<IrradianceVolume>(world, entity, registry, payload);
    if (scalar.IsOk())
        return scalar;

    // The axis-spacing candidate also wrote schema 1, but with all three fields. Its exact
    // descriptor is confined to this explicit migration; the current registry is unchanged.
    DUCT_TRY_ASSIGN(auto current, registry.GetComponentType(IrradianceVolume::StaticTypeHash()));
    auto descriptor = current.get();
    descriptor.schemaVersion = 1;
    for (auto& property : descriptor.properties)
        property.version = 1;
    duct::core::TypeRegistry axisTypes;
    DUCT_TRY(axisTypes.RegisterComponent(std::move(descriptor)));
    return ReadPayloadImpl<IrradianceVolume>(world, entity, axisTypes, payload);
}

auto RegisterComponentPersistence(ComponentPersistenceEntry entry,
                                  duct::core::TypeRegistry& registry) -> duct::Result<void> {
    if (entry.typeHash == 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene persistence entry requires a non-zero type hash",
                                       duct::ErrorSubsystem::Serialization);
    }
    if (entry.has == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene persistence entry requires a presence predicate",
                                       duct::ErrorSubsystem::Serialization);
    }
    if (entry.persistence == ComponentPersistence::Persistable &&
        (entry.writePayload == nullptr || entry.readPayload == nullptr)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Persistable scene persistence entry requires payload codecs",
            duct::ErrorSubsystem::Serialization);
    }

    auto typeResult = registry.GetComponentType(entry.typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::ComponentTypeNotFound,
            "Scene persistence entry type is not registered in TypeRegistry",
            duct::ErrorSubsystem::Serialization);
    }
    const auto& desc = typeResult.Unwrap().get();
    if (entry.schemaVersion == 0) {
        entry.schemaVersion = desc.schemaVersion;
    } else if (entry.schemaVersion != desc.schemaVersion) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Scene persistence entry schema version does not match TypeRegistry",
            duct::ErrorSubsystem::Serialization);
    }

    auto& table = EntryTableInstance();
    auto existing = table.find(entry.typeHash);
    if (existing != table.end()) {
        const auto& current = existing->second;
        if (current.persistence != entry.persistence ||
            current.schemaVersion != entry.schemaVersion || current.has != entry.has ||
            current.writePayload != entry.writePayload ||
            current.readPayload != entry.readPayload) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Scene persistence entry re-registration differs",
                                           duct::ErrorSubsystem::Serialization);
        }
        return duct::Result<void>::Ok();
    }

    table.emplace(entry.typeHash, std::move(entry));
    return duct::Result<void>::Ok();
}

auto RegisterPersistenceDefaults(duct::core::TypeRegistry& registry) -> duct::Result<void> {
    serial::ReflectionRegistry refReg(registry);
    DUCT_TRY(Transform::RegisterReflection(refReg));
    DUCT_TRY(MeshRenderer::RegisterReflection(refReg));
    DUCT_TRY(DirectionalLight::RegisterReflection(refReg));
    DUCT_TRY(PointLight::RegisterReflection(refReg));
    DUCT_TRY(SpotLight::RegisterReflection(refReg));
    DUCT_TRY(RectangleLight::RegisterReflection(refReg));
    DUCT_TRY(EnvironmentComponent::RegisterReflection(refReg));
    DUCT_TRY(OceanComponent::RegisterReflection(refReg));
    DUCT_TRY(ReflectionProbe::RegisterReflection(refReg));
    DUCT_TRY(IrradianceVolume::RegisterReflection(refReg));

    DUCT_TRY(RegisterComponentPersistence(MakeEntry<Transform>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<MeshRenderer>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<DirectionalLight>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<PointLight>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<SpotLight>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<RectangleLight>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<EnvironmentComponent>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<OceanComponent>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<ReflectionProbe>(), registry));
    DUCT_TRY(RegisterComponentPersistence(MakeEntry<IrradianceVolume>(), registry));
    return duct::Result<void>::Ok();
}

auto FindComponentPersistence(std::uint64_t typeHash)
    -> std::optional<const ComponentPersistenceEntry*> {
    auto& table = EntryTableInstance();
    auto found = table.find(typeHash);
    if (found == table.end()) {
        return std::nullopt;
    }
    return &found->second;
}

void ForEachComponentPersistence(
    const std::function<void(const ComponentPersistenceEntry&)>& callback) {
    if (callback == nullptr) {
        DUCT_ASSERT(false, "ForEachSceneComponentPersistence callback must not be null");
        return;
    }
    auto& table = EntryTableInstance();
    for (const auto& [typeHash, entry] : table) {
        (void)typeHash;
        callback(entry);
    }
}

} // namespace duct::scene
