#include "engine/ecs/component_inspector_registry.h"

#include <string>
#include <utility>

namespace duct::ecs {

auto ComponentInspectorRegistry::RegisterAccessor(std::uint64_t typeHash, Accessor accessor,
                                                  const void* defaultInstance) -> Result<void> {
    if (typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentInspectorRegistry: typeHash must not be 0",
                                 duct::ErrorSubsystem::ECS);
    }
    if (!accessor) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentInspectorRegistry: accessor must not be empty",
                                 duct::ErrorSubsystem::ECS);
    }
    if (accessors_.contains(typeHash)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "ComponentInspectorRegistry: accessor already registered",
                                 duct::ErrorSubsystem::ECS);
    }
    accessors_.emplace(typeHash, Entry{std::move(accessor), defaultInstance});
    return Result<void>::Ok();
}

auto ComponentInspectorRegistry::GetInstance(const World& world, EntityHandle entity,
                                             std::uint64_t typeHash) const
    -> Result<ComponentInstanceView> {
    auto it = accessors_.find(typeHash);
    if (it == accessors_.end()) {
        // Unregistered type is a contract error, never a silent empty view.
        return Result<ComponentInstanceView>::Err(
            ErrorCode::ComponentTypeNotFound,
            "ComponentInspectorRegistry: no accessor registered for type hash",
            duct::ErrorSubsystem::ECS);
    }

    auto resolved = it->second.accessor(world, entity);
    if (resolved.IsErr()) {
        // Propagate EntityNotFound (and any other access error) verbatim.
        return Result<ComponentInstanceView>::Err(std::move(resolved).TakeError());
    }

    // Ok(nullptr) -> entity valid but component absent (empty view).
    return Result<ComponentInstanceView>::Ok(
        ComponentInstanceView{.instance = resolved.Unwrap(), .typeHash = typeHash});
}

auto ComponentInspectorRegistry::GetDefaultInstance(std::uint64_t typeHash) const noexcept -> const
    void* {
    const auto it = accessors_.find(typeHash);
    return it == accessors_.end() ? nullptr : it->second.defaultInstance;
}

auto ComponentInspectorRegistry::Contains(std::uint64_t typeHash) const noexcept -> bool {
    return accessors_.contains(typeHash);
}

} // namespace duct::ecs
