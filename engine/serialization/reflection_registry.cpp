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

} // namespace duct::serial
