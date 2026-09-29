#include "engine/core/reflection/type_registry.h"

#include "engine/core/error/assert.h"

#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::core {

namespace {

struct PropertyStorageRange {
    std::size_t offset = 0;
    std::size_t size = 0;
};

[[nodiscard]] auto RangesOverlap(const PropertyStorageRange& lhs,
                                 const PropertyStorageRange& rhs) noexcept -> bool {
    const auto lhsEnd = lhs.offset + lhs.size;
    const auto rhsEnd = rhs.offset + rhs.size;
    return lhs.offset < rhsEnd && rhs.offset < lhsEnd;
}

[[nodiscard]] auto IsPowerOfTwo(std::size_t value) noexcept -> bool {
    return value != 0 && (value & (value - std::size_t{1})) == 0;
}

[[nodiscard]] auto IsSupportedEnumWidth(std::size_t value) noexcept -> bool {
    return value == 1 || value == 2 || value == 4 || value == 8;
}

[[nodiscard]] auto UsesPhysicalStorageRange(const PropertyInfo& property) noexcept -> bool {
    return property.access.kind != PropertyAccessKind::Callback;
}

[[nodiscard]] auto ValidateComponentProperties(const ComponentTypeDesc& desc) -> Result<void> {
    if (desc.schemaVersion == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "schemaVersion must be greater than 0",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.schemaVersion > std::numeric_limits<std::uint16_t>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, "schemaVersion exceeds u16 format limit",
                                 duct::ErrorSubsystem::Core);
    }

    std::unordered_set<std::string> propertyNames;
    std::vector<PropertyStorageRange> ranges;
    ranges.reserve(desc.properties.size());
    std::uint32_t maxPropertyVersion = 1;

    for (const auto& property : desc.properties) {
        if (property.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "property name must not be empty",
                                     duct::ErrorSubsystem::Core);
        }
        if (!propertyNames.insert(property.name).second) {
            return Result<void>::Err(ErrorCode::AlreadyExists, "duplicate property name",
                                     duct::ErrorSubsystem::Core);
        }
        if (property.version == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "property version must be greater than 0",
                                     duct::ErrorSubsystem::Core);
        }
        if (property.size == 0) {
            return Result<void>::Err(ErrorCode::InvalidData, "property size must be greater than 0",
                                     duct::ErrorSubsystem::Core);
        }
        if (property.type == PropertyType::Enum) {
            if (property.enumHash == 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "enum property enumHash must not be 0",
                                         duct::ErrorSubsystem::Core);
            }
            if (!IsSupportedEnumWidth(property.size)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "enum property size must be 1, 2, 4, or 8 bytes",
                                         duct::ErrorSubsystem::Core);
            }
            if (property.access.kind != PropertyAccessKind::OffsetTrivialCopy) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "enum property requires OffsetTrivialCopy underlying storage",
                    duct::ErrorSubsystem::Core);
            }
        } else if (property.enumHash != 0) {
            return Result<void>::Err(ErrorCode::InvalidData, "non-enum property enumHash must be 0",
                                     duct::ErrorSubsystem::Core);
        }
        if (property.type == PropertyType::Array) {
            if (property.elementType == PropertyType::Unknown ||
                property.elementType == PropertyType::Array) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "array property element type must be set and must not be an array",
                    duct::ErrorSubsystem::Core);
            }
        } else if (property.elementType != PropertyType::Unknown) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "non-array property element type must be Unknown",
                                     duct::ErrorSubsystem::Core);
        }
        if (property.offset > desc.size || property.size > desc.size - property.offset) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "property storage extends beyond component size",
                                     duct::ErrorSubsystem::Core);
        }

        if (property.version > maxPropertyVersion) {
            maxPropertyVersion = property.version;
        }

        if (!UsesPhysicalStorageRange(property)) {
            continue;
        }

        const PropertyStorageRange current{
            .offset = property.offset,
            .size = property.size,
        };
        for (const auto& existing : ranges) {
            if (RangesOverlap(current, existing)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "property storage ranges must not overlap",
                                         duct::ErrorSubsystem::Core);
            }
        }
        ranges.push_back(current);
    }

    if (desc.schemaVersion < maxPropertyVersion) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "schemaVersion must cover all property versions",
                                 duct::ErrorSubsystem::Core);
    }

    return Result<void>::Ok();
}

} // namespace

auto PropertyInfo::HasHint(PropertyHints hint) const noexcept -> bool {
    return (hints & hint) == hint;
}

auto PropertyInfo::IsVisible() const noexcept -> bool {
    return !HasHint(PropertyHints::Hidden);
}

auto PropertyInfo::CanWrite() const noexcept -> bool {
    return IsVisible() && !HasHint(PropertyHints::ReadOnly);
}

auto PropertyInfo::ShouldSerialize() const noexcept -> bool {
    return !HasHint(PropertyHints::Transient);
}

auto PropertyInfo::CopyValue(const void* object, void* outValue) const -> Result<void> {
    if (!IsVisible()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Hidden property cannot be read",
                                 duct::ErrorSubsystem::Core);
    }
    if (object == nullptr || outValue == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "PropertyInfo::CopyValue null pointer",
                                 duct::ErrorSubsystem::Core);
    }

    switch (access.kind) {
    case PropertyAccessKind::OffsetTrivialCopy:
        std::memcpy(outValue, static_cast<const std::byte*>(object) + offset, size);
        return Result<void>::Ok();
    case PropertyAccessKind::Callback:
        if (access.getter == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "Property getter is not registered",
                                     duct::ErrorSubsystem::Core);
        }
        return access.getter(object, outValue);
    case PropertyAccessKind::None:
        break;
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Property accessor is not registered",
                             duct::ErrorSubsystem::Core);
}

auto PropertyInfo::SetRawValue(void* object, const void* value) const -> Result<void> {
    if (!CanWrite()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Property is not writable",
                                 duct::ErrorSubsystem::Core);
    }
    if (object == nullptr || value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "PropertyInfo::SetRawValue null pointer",
                                 duct::ErrorSubsystem::Core);
    }

    switch (access.kind) {
    case PropertyAccessKind::OffsetTrivialCopy:
        std::memcpy(static_cast<std::byte*>(object) + offset, value, size);
        return Result<void>::Ok();
    case PropertyAccessKind::Callback:
        if (access.setter == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "Property setter is not registered",
                                     duct::ErrorSubsystem::Core);
        }
        return access.setter(object, value);
    case PropertyAccessKind::None:
        break;
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Property accessor is not registered",
                             duct::ErrorSubsystem::Core);
}

auto EnumTypeDesc::GetRawValue(std::string_view valueName) const -> Result<std::uint64_t> {
    for (const auto& value : values) {
        if (value.name == valueName) {
            return Result<std::uint64_t>::Ok(value.rawValue);
        }
    }
    return Result<std::uint64_t>::Err(ErrorCode::InvalidData, "Enum value name is not registered",
                                      duct::ErrorSubsystem::Core);
}

auto EnumTypeDesc::GetName(std::uint64_t rawValue) const -> Result<std::string_view> {
    for (const auto& enumValue : values) {
        if (enumValue.rawValue == rawValue) {
            return Result<std::string_view>::Ok(enumValue.name);
        }
    }
    return Result<std::string_view>::Err(ErrorCode::InvalidData, "Enum raw value is not registered",
                                         duct::ErrorSubsystem::Core);
}

auto TypeRegistry::RegisterComponent(ComponentTypeDesc desc) -> Result<void> {
    // Validate required fields
    if (desc.typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "typeHash must not be 0",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.typeName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "typeName must not be empty",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "size must be greater than 0",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.alignment == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "alignment must be greater than 0",
                                 duct::ErrorSubsystem::Core);
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return Result<void>::Err(ErrorCode::InvalidData, "alignment must be a power of two",
                                 duct::ErrorSubsystem::Core);
    }

    auto propertyResult = ValidateComponentProperties(desc);
    if (propertyResult.IsErr()) {
        return propertyResult;
    }

    // Check for duplicate typeHash
    if (auto existing = entries_.find(desc.typeHash); existing != entries_.end()) {
        if (existing->second.typeName != desc.typeName) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "typeHash collision: registered names differ",
                                     duct::ErrorSubsystem::Core);
        }
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "typeHash and typeName already registered",
                                 duct::ErrorSubsystem::Core);
    }

    // Check for duplicate typeName
    if (nameIndex_.contains(desc.typeName)) {
        return Result<void>::Err(ErrorCode::AlreadyExists, "typeName already registered",
                                 duct::ErrorSubsystem::Core);
    }

    // All validations passed — insert atomically (no partial state on failure above)
    const auto hash = desc.typeHash;
    auto name = desc.typeName; // copy before move

    entries_.emplace(hash, std::move(desc));
    nameIndex_.emplace(std::move(name), hash);

    return Result<void>::Ok();
}

auto TypeRegistry::RegisterEnum(EnumTypeDesc desc) -> Result<void> {
    if (desc.enumHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "enumHash must not be 0",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.enumName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "enumName must not be empty",
                                 duct::ErrorSubsystem::Core);
    }
    if (desc.values.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "enum values must not be empty",
                                 duct::ErrorSubsystem::Core);
    }
    if (!IsSupportedEnumWidth(desc.underlyingSize)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "enum underlying size must be 1, 2, 4, or 8 bytes",
                                 duct::ErrorSubsystem::Core);
    }

    std::unordered_set<std::string> valueNames;
    std::unordered_set<std::uint64_t> valueRawValues;
    for (const auto& value : desc.values) {
        if (value.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "enum value name must not be empty",
                                     duct::ErrorSubsystem::Core);
        }
        if (!valueNames.insert(value.name).second) {
            return Result<void>::Err(ErrorCode::AlreadyExists, "duplicate enum value name",
                                     duct::ErrorSubsystem::Core);
        }
        if (CanonicalizeEnumRawValue(value.rawValue, desc.underlyingSize) != value.rawValue) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "enum raw value exceeds underlying storage width",
                                     duct::ErrorSubsystem::Core);
        }
        if (!valueRawValues.insert(value.rawValue).second) {
            return Result<void>::Err(ErrorCode::AlreadyExists, "duplicate enum raw value",
                                     duct::ErrorSubsystem::Core);
        }
    }

    if (auto existing = enumEntries_.find(desc.enumHash); existing != enumEntries_.end()) {
        if (existing->second.enumName != desc.enumName) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "enumHash collision: registered names differ",
                                     duct::ErrorSubsystem::Core);
        }
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "enumHash and enumName already registered",
                                 duct::ErrorSubsystem::Core);
    }

    if (enumNameIndex_.contains(desc.enumName)) {
        return Result<void>::Err(ErrorCode::AlreadyExists, "enumName already registered",
                                 duct::ErrorSubsystem::Core);
    }

    const auto hash = desc.enumHash;
    auto name = desc.enumName;
    enumEntries_.emplace(hash, std::move(desc));
    enumNameIndex_.emplace(std::move(name), hash);
    return Result<void>::Ok();
}

auto TypeRegistry::GetComponentType(std::uint64_t typeHash) const
    -> Result<std::reference_wrapper<const ComponentTypeDesc>> {
    auto it = entries_.find(typeHash);
    if (it == entries_.end()) {
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Component type hash not registered",
            duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<const ComponentTypeDesc>>::Ok(std::cref(it->second));
}

auto TypeRegistry::GetComponentType(std::string_view typeName) const
    -> Result<std::reference_wrapper<const ComponentTypeDesc>> {
    auto it = nameIndex_.find(std::string(typeName));
    if (it == nameIndex_.end()) {
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Component type name not registered",
            duct::ErrorSubsystem::Core);
    }
    auto entryIt = entries_.find(it->second);
    if (entryIt == entries_.end()) {
        // Internal inconsistency — nameIndex points to missing entry
        DUCT_ASSERT(false, "nameIndex references missing typeHash in entries_");
        return Result<std::reference_wrapper<const ComponentTypeDesc>>::Err(
            ErrorCode::InvalidData, "Type registry name index references a missing entry",
            duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<const ComponentTypeDesc>>::Ok(std::cref(entryIt->second));
}

auto TypeRegistry::GetEnumType(std::uint64_t enumHash) const
    -> Result<std::reference_wrapper<const EnumTypeDesc>> {
    auto it = enumEntries_.find(enumHash);
    if (it == enumEntries_.end()) {
        return Result<std::reference_wrapper<const EnumTypeDesc>>::Err(
            ErrorCode::InvalidData, "Enum hash not registered", duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<const EnumTypeDesc>>::Ok(std::cref(it->second));
}

auto TypeRegistry::GetEnumType(std::string_view enumName) const
    -> Result<std::reference_wrapper<const EnumTypeDesc>> {
    auto it = enumNameIndex_.find(std::string(enumName));
    if (it == enumNameIndex_.end()) {
        return Result<std::reference_wrapper<const EnumTypeDesc>>::Err(
            ErrorCode::InvalidData, "Enum name not registered", duct::ErrorSubsystem::Core);
    }
    auto entryIt = enumEntries_.find(it->second);
    if (entryIt == enumEntries_.end()) {
        DUCT_ASSERT(false, "enumNameIndex references missing enumHash in enumEntries_");
        return Result<std::reference_wrapper<const EnumTypeDesc>>::Err(
            ErrorCode::InvalidData, "Enum registry name index references a missing entry",
            duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<const EnumTypeDesc>>::Ok(std::cref(entryIt->second));
}

auto TypeRegistry::ValidateStoredTypeIdentity(std::uint64_t storedTypeHash,
                                              std::string_view storedTypeName) const
    -> Result<void> {
    auto localType = GetComponentType(storedTypeHash);
    if (localType.IsErr()) {
        return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                 "Stored type hash is not registered locally",
                                 duct::ErrorSubsystem::Core);
    }

    if (localType.Unwrap().get().typeName != storedTypeName) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Stored type name does not match local registered type name",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

void TypeRegistry::ForEachComponent(
    const std::function<void(const ComponentTypeDesc&)>& callback) const {
    if (!callback) {
        DUCT_ASSERT(false, "ForEachComponent callback must not be null");
        return;
    }
    for (const auto& [hash, desc] : entries_) {
        callback(desc);
    }
}

void TypeRegistry::Clear() {
    entries_.clear();
    nameIndex_.clear();
    enumEntries_.clear();
    enumNameIndex_.clear();
}

auto TypeRegistry::GetCount() const noexcept -> std::size_t {
    return entries_.size();
}

auto TypeRegistry::GetEnumCount() const noexcept -> std::size_t {
    return enumEntries_.size();
}

} // namespace duct::core
