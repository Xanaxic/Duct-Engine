#include "reflection_registry.h"

#include "engine/core/error/assert.h"

#include <cstddef>
#include <functional>

namespace duct::serial {

namespace {

[[nodiscard]] auto EnumMetadataEquals(const duct::core::EnumTypeDesc& lhs,
                                      const duct::core::EnumTypeDesc& rhs) noexcept -> bool {
    if (lhs.enumHash != rhs.enumHash || lhs.enumName != rhs.enumName ||
        lhs.isFlags != rhs.isFlags || lhs.underlyingSize != rhs.underlyingSize ||
        lhs.underlyingIsSigned != rhs.underlyingIsSigned ||
        lhs.values.size() != rhs.values.size()) {
        return false;
    }

    for (std::size_t i = 0; i < lhs.values.size(); ++i) {
        if (lhs.values[i].name != rhs.values[i].name ||
            lhs.values[i].rawValue != rhs.values[i].rawValue) {
            return false;
        }
    }
    return true;
}

} // namespace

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
    // Idempotent only for byte-for-byte equivalent enum metadata. Same hash/name
    // with different values or flags would make inspectors resolve stale names.
    if (auto existing = registry_->GetEnumType(desc.enumHash); existing.IsOk()) {
        if (EnumMetadataEquals(existing.Unwrap().get(), desc)) {
            return duct::Result<void>::Ok();
        }
        if (existing.Unwrap().get().enumName == desc.enumName) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists, "Enum metadata mismatch",
                                           duct::ErrorSubsystem::Serialization);
        }
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Enum hash collision: registered enum name differs",
                                       duct::ErrorSubsystem::Serialization);
    }
    return registry_->RegisterEnum(std::move(desc));
}

} // namespace duct::serial
