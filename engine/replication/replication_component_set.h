#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/component_inspector_registry.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::replication {

/// Replication-facing component registration set.
///
/// This is not a generic wrapper over the ECS inspector/editor registries. It
/// enforces the replication invariant that a component type is registered once
/// for all three uses: read access, write access, and schema inclusion. Returned
/// instance pointers are borrowed from World storage and are valid only until the
/// next mutation of that World.
class ReplicationComponentSet {
  public:
    template <typename T> [[nodiscard]] auto RegisterReplicatedComponent() -> Result<void> {
        const std::uint64_t typeHash = T::StaticTypeHash();
        if (typeHash == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ReplicationComponentSet: type hash must not be 0",
                                     duct::ErrorSubsystem::Networking);
        }
        if (Contains(typeHash)) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "ReplicationComponentSet: component already registered",
                                     duct::ErrorSubsystem::Networking);
        }

        auto readResult = inspectors_.RegisterComponent<T>(typeHash);
        if (readResult.IsErr()) {
            return readResult;
        }
        auto writeResult = editors_.RegisterComponent<T>(typeHash);
        if (writeResult.IsErr()) {
            return writeResult;
        }

        registeredTypeHashes_.push_back(typeHash);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Contains(std::uint64_t typeHash) const noexcept -> bool;
    [[nodiscard]] auto RegisteredTypeHashes() const noexcept -> std::span<const std::uint64_t>;

    [[nodiscard]] auto GetReadOnlyInstance(const ecs::World& world, ecs::EntityHandle entity,
                                           std::uint64_t typeHash) const
        -> Result<ecs::ComponentInstanceView>;

    [[nodiscard]] auto GetMutableInstance(ecs::World& world, ecs::EntityHandle entity,
                                          std::uint64_t typeHash) const
        -> Result<ecs::MutableComponentInstanceView>;

  private:
    ecs::ComponentInspectorRegistry inspectors_;
    ecs::ComponentEditorRegistry editors_;
    std::vector<std::uint64_t> registeredTypeHashes_;
};

} // namespace duct::replication
