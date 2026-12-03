#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/world.h"

#include <cstdint>
#include <functional>
#include <unordered_map>

namespace duct::ecs {

/// A read-only, type-erased view of one component instance on one entity.
///
/// `instance` is a borrowed pointer into the World's storage, valid only for the
/// current frame / until the World is mutated. Callers (editor panels) MUST treat
/// it as frame-local and never store it across frames. `typeHash` identifies the
/// component type (matches the reflection TypeRegistry hash) so the caller can
/// look up the matching ComponentTypeDesc to interpret the bytes.
///
/// A null `instance` with an Ok result means "the entity is valid but does not
/// have this component" — distinct from the errors returned by GetInstance.
struct ComponentInstanceView {
    const void* instance = nullptr;
    std::uint64_t typeHash = 0;

    [[nodiscard]] auto IsPresent() const noexcept -> bool { return instance != nullptr; }
};

/// Read-only foundation that lets non-template code (the editor Inspector) fetch
/// a component instance by its reflection type hash, without the World exposing
/// its private EnTT registry or the caller hardcoding component types.
///
/// Each registered accessor internally wraps the existing typed
/// `World::GetComponent<T>() const`, so this adds no new access path into ECS
/// storage — it only erases the static type at the call site.
///
/// Error contract (kept deliberately distinct):
///   * unregistered type hash      -> Err(ComponentTypeNotFound)  (a contract bug)
///   * valid entity, no component  -> Ok(empty view)              (normal: skip it)
///   * invalid/stale entity        -> Err(EntityNotFound)         (propagated)
class ComponentInspectorRegistry {
  public:
    /// Signature of a type-erased read-only accessor: resolves the component on
    /// `entity` in `world`, returning a borrowed pointer (or Ok(nullptr) when the
    /// entity lacks the component, or Err for an invalid entity).
    using Accessor = std::function<Result<const void*>(const World&, EntityHandle)>;

    /// Register a read-only accessor for the component identified by `typeHash`.
    /// Registering the same hash twice is rejected (AlreadyExists) to surface
    /// accidental double-registration with mismatched accessors.
    [[nodiscard]] auto RegisterAccessor(std::uint64_t typeHash, Accessor accessor,
                                        const void* defaultInstance = nullptr) -> Result<void>;

    /// Registry-owned type metadata; the typed default has static storage duration.
    [[nodiscard]] auto GetDefaultInstance(std::uint64_t typeHash) const noexcept -> const void*;

    /// Convenience: register the accessor for component type `T`, wrapping
    /// `World::GetComponent<T>() const`. `typeHash` must be T's reflection hash
    /// (the registry stays decoupled from the reflection macros, so the caller
    /// supplies it explicitly — typically `T::StaticTypeHash()`).
    template <typename T>
    [[nodiscard]] auto RegisterComponent(std::uint64_t typeHash) -> Result<void> {
        static const T defaults{};
        return RegisterAccessor(
            typeHash,
            [](const World& world, EntityHandle entity) -> Result<const void*> {
                auto result = world.GetComponent<T>(entity);
                if (result.IsOk()) {
                    return Result<const void*>::Ok(
                        static_cast<const void*>(&result.Unwrap().get()));
                }
                // Entity valid but component absent -> empty view, not an
                // error.
                if (result.GetError().Code() == ErrorCode::ComponentRequired) {
                    return Result<const void*>::Ok(nullptr);
                }
                // Invalid/stale entity (EntityNotFound) and anything else ->
                // propagate.
                return Result<const void*>::Err(std::move(result).TakeError());
            },
            &defaults);
    }

    /// Resolve the component `typeHash` on `entity`. See the class error contract.
    [[nodiscard]] auto GetInstance(const World& world, EntityHandle entity,
                                   std::uint64_t typeHash) const -> Result<ComponentInstanceView>;

    /// True if an accessor is registered for `typeHash`.
    [[nodiscard]] auto Contains(std::uint64_t typeHash) const noexcept -> bool;

    [[nodiscard]] auto GetCount() const noexcept -> std::size_t { return accessors_.size(); }

  private:
    struct Entry {
        Accessor accessor;
        const void* defaultInstance;
    };
    std::unordered_map<std::uint64_t, Entry> accessors_{};
};

} // namespace duct::ecs
