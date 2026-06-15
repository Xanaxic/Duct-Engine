#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/world.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace duct::ecs {

/// A mutable, type-erased view of one component instance on one entity.
///
/// `instance` is a borrowed pointer into World storage. It is valid only for the
/// current frame / until the World is mutated. This is intentionally distinct
/// from ComponentInstanceView so read-only accessors cannot accidentally supply
/// writable storage.
struct MutableComponentInstanceView {
    void* instance = nullptr;
    std::uint64_t typeHash = 0;

    [[nodiscard]] auto IsPresent() const noexcept -> bool { return instance != nullptr; }
};

/// Mutable counterpart to ComponentInspectorRegistry.
///
/// The editor Inspector uses this registry only on the explicit writeback path.
/// The existing read-only registry remains a separate type with separate storage
/// so the "read-only inspector view" contract is not weakened.
class ComponentEditorRegistry {
  public:
    /// Type-erased mutable accessor. Returns Ok(nullptr) when the entity is valid
    /// but does not have the component, and Err for invalid entities.
    using Accessor = std::function<Result<void*>(World&, EntityHandle)>;

    /// Register a mutable accessor for the component identified by `typeHash`.
    [[nodiscard]] auto RegisterAccessor(std::uint64_t typeHash, Accessor accessor) -> Result<void>;

    /// Convenience: register the accessor for component type `T`, wrapping the
    /// non-const World::GetComponent<T>() overload.
    template <typename T>
    [[nodiscard]] auto RegisterComponent(std::uint64_t typeHash) -> Result<void> {
        return RegisterAccessor(typeHash, [](World& world, EntityHandle entity) -> Result<void*> {
            auto result = world.GetComponent<T>(entity);
            if (result.IsOk()) {
                return Result<void*>::Ok(static_cast<void*>(&result.Unwrap().get()));
            }
            if (result.GetError() == ErrorCode::ComponentRequired) {
                return Result<void*>::Ok(nullptr);
            }
            return Result<void*>::Err(result.GetError(), std::string(result.GetMessage()));
        });
    }

    /// Resolve the component `typeHash` on `entity`.
    [[nodiscard]] auto GetInstance(World& world, EntityHandle entity, std::uint64_t typeHash) const
        -> Result<MutableComponentInstanceView>;

    /// True if an accessor is registered for `typeHash`.
    [[nodiscard]] auto Contains(std::uint64_t typeHash) const noexcept -> bool;

    [[nodiscard]] auto GetCount() const noexcept -> std::size_t { return accessors_.size(); }

  private:
    std::unordered_map<std::uint64_t, Accessor> accessors_{};
};

} // namespace duct::ecs
