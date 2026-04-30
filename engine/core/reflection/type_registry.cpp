#include "engine/core/reflection/type_registry.h"

#include "engine/core/error/assert.h"

#include <utility>

namespace duct {
namespace core {

auto TypeRegistry::RegisterComponent(ComponentTypeDesc desc) -> Result<void> {
    // Validate required fields
    if (desc.typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "typeHash must not be 0");
    }
    if (desc.typeName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "typeName must not be empty");
    }
    if (desc.size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "size must be greater than 0");
    }
    if (desc.alignment == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "alignment must be greater than 0");
    }

    // Check for duplicate typeHash
    if (entries_.contains(desc.typeHash)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
            "typeHash already registered");
    }

    // Check for duplicate typeName
    if (nameIndex_.contains(desc.typeName)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
            "typeName already registered");
    }

    // All validations passed — insert atomically (no partial state on failure above)
    const auto hash = desc.typeHash;
    auto name = desc.typeName; // copy before move

    entries_.emplace(hash, std::move(desc));
    nameIndex_.emplace(std::move(name), hash);

    return Result<void>::Ok();
}

auto TypeRegistry::GetComponentType(std::uint64_t typeHash) const
    -> Result<std::reference_wrapper<const ComponentTypeDesc>> {
    auto it = entries_.find(typeHash);
    if (it == entries_.end()) {
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Component type hash not registered");
    }
    return Result<std::reference_wrapper<const ComponentTypeDesc>>::Ok(std::cref(it->second));
}

auto TypeRegistry::GetComponentType(std::string_view typeName) const
    -> Result<std::reference_wrapper<const ComponentTypeDesc>> {
    auto it = nameIndex_.find(std::string(typeName));
    if (it == nameIndex_.end()) {
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Component type name not registered");
    }
    auto entryIt = entries_.find(it->second);
    if (entryIt == entries_.end()) {
        // Internal inconsistency — nameIndex points to missing entry
        DUCT_ASSERT(false, "nameIndex references missing typeHash in entries_");
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Type registry name index references a missing entry");
    }
    return Result<std::reference_wrapper<const ComponentTypeDesc>>::Ok(std::cref(entryIt->second));
}

void TypeRegistry::ForEachComponent(std::function<void(const ComponentTypeDesc&)> callback) const {
    if (!callback) {
        DUCT_ASSERT(false, "ForEachComponent callback must not be null");
        return;
    }
    for (const auto& [hash, desc] : entries_) {
        callback(desc);
    }
}

auto TypeRegistry::Clear() -> void {
    entries_.clear();
    nameIndex_.clear();
}

auto TypeRegistry::GetCount() const noexcept -> std::size_t {
    return entries_.size();
}

} // namespace core
} // namespace duct
