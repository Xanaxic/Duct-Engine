#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::scene {

/// Explicit classification of scene components for persistence: a type's
/// persistence behavior is decided by an entry here, never by whether the
/// serializer includes its header. Types in the TypeRegistry but absent from
/// the table make Save fail; unpersisted types load as opaque records.
enum class ComponentPersistence : std::uint8_t {
    // Present entities get a typed record; absent entities get none.
    Persistable,
    // Presence on an entity makes Save Err. Never decoded on load; a file
    // record with this typeHash is treated as an unknown opaque record.
    Forbidden,
};

using ComponentHasFn = bool (*)(const duct::ecs::World& world, duct::ecs::EntityHandle entity);
using ComponentWritePayloadFn = duct::Result<void> (*)(const duct::ecs::World& world,
                                                       duct::ecs::EntityHandle entity,
                                                       duct::core::TypeRegistry& registry,
                                                       std::vector<std::byte>& outPayload);
using ComponentReadPayloadFn = duct::Result<void> (*)(duct::ecs::World& world,
                                                      duct::ecs::EntityHandle entity,
                                                      duct::core::TypeRegistry& registry,
                                                      std::span<const std::byte> payload);

struct ComponentPersistenceEntry {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    ComponentPersistence persistence = ComponentPersistence::Persistable;
    // Type-erased presence predicate, required for both classifications.
    ComponentHasFn has = nullptr;
    // Persistable only. Payloads are single-object BinaryWriter documents.
    ComponentWritePayloadFn writePayload = nullptr;
    ComponentReadPayloadFn readPayload = nullptr;
};

/// Registers (or idempotently re-registers) one classification entry. The type
/// must already be registered in `registry`; schemaVersion is validated
/// against the registry (0 means "take the registry value"). Re-registering an
/// identical entry is Ok; a different one is Err(AlreadyExists).
[[nodiscard]] auto RegisterComponentPersistence(ComponentPersistenceEntry entry,
                                                duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

/// Registers reflection metadata (idempotent) plus classification entries for
/// the built-in persistable scene components. Called by Serializer::Save /
/// Load so a bare TypeRegistry always gets the default set. Classification is
/// keyed by typeHash (process-global type identity), not by TypeRegistry
/// instance: the same type cannot be Forbidden in one registry and
/// unclassified in another.
[[nodiscard]] auto RegisterPersistenceDefaults(duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

// Explicit editor migration of the scalar-only and pre-versioned axis-spacing writers.
// Both used schema 1; their complete, checksummed object layouts are validated separately.
[[nodiscard]] auto ReadEnvironmentSchema5(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                                          duct::core::TypeRegistry& registry,
                                          std::span<const std::byte> payload) -> Result<void>;

[[nodiscard]] auto
ReadIrradianceVolumeSchema1(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                            duct::core::TypeRegistry& registry, std::span<const std::byte> payload)
    -> duct::Result<void>;

/// Looks up a classification entry by stable type hash. Returns std::nullopt
/// for types that are not classified (neither Persistable nor Forbidden).
[[nodiscard]] auto FindComponentPersistence(std::uint64_t typeHash)
    -> std::optional<const ComponentPersistenceEntry*>;

/// Iterates the classification table. Registration order is not a contract;
/// callers that need a deterministic order must sort by typeHash themselves.
void ForEachComponentPersistence(
    const std::function<void(const ComponentPersistenceEntry&)>& callback);

} // namespace duct::scene
