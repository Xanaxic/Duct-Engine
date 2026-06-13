#include "reflection_registry.h"

#include "engine/core/error/assert.h"

#include <functional>

namespace duct::serial {

ReflectionRegistry::ReflectionRegistry(duct::core::TypeRegistry& registry) : registry_(&registry) {
    DUCT_ASSERT(registry_ != nullptr, "ReflectionRegistry requires non-null TypeRegistry");
}

auto ReflectionRegistry::Contains(std::uint64_t typeHash) const -> bool {
    return registry_->GetComponentType(typeHash).IsOk();
}

auto ReflectionRegistry::Register(duct::core::ComponentTypeDesc desc) -> duct::Result<void> {
    return registry_->RegisterComponent(std::move(desc));
}

auto ReflectionRegistry::GetType(std::uint64_t typeHash) const
    -> duct::Result<std::reference_wrapper<const duct::core::ComponentTypeDesc>> {
    return registry_->GetComponentType(typeHash);
}

auto ReflectionRegistry::ValidateStoredTypeIdentity(std::uint64_t storedTypeHash,
                                                    std::string_view storedTypeName) const
    -> duct::Result<void> {
    return registry_->ValidateStoredTypeIdentity(storedTypeHash, storedTypeName);
}

auto ReflectionRegistry::ContainsEnum(std::uint64_t enumHash) const -> bool {
    return registry_->GetEnumType(enumHash).IsOk();
}

auto ReflectionRegistry::RegisterEnum(duct::core::EnumTypeDesc desc) -> duct::Result<void> {
    // Idempotent for an identical enum already registered (same hash + name),
    // mirroring component Register: re-registering the same enum from a second
    // call site (e.g. another component's reflection block) is not an error.
    if (auto existing = registry_->GetEnumType(desc.enumHash); existing.IsOk()) {
        if (existing.Unwrap().get().enumName == desc.enumName) {
            return duct::Result<void>::Ok();
        }
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Enum hash collision: registered enum name differs");
    }
    return registry_->RegisterEnum(std::move(desc));
}

} // namespace duct::serial
