#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::core {

enum class PropertyType : std::uint8_t {
    Unknown,
    Bool,
    Int8,
    Int16,
    Int32,
    Int64,
    Uint8,
    Uint16,
    Uint32,
    Uint64,
    Float32,
    Float64,
    String,
    Float2,
    Float3,
    Float4,
    Double2,
    Double3,
    Double4,
    Quat,
    EntityHandle,
    ResourceHandle,
    AssetId,
    SceneEntityId,
    Enum,
    Array,
};

enum class PropertyHints : std::uint32_t {
    None = 0,
    ReadOnly = 1 << 0,
    Hidden = 1 << 1,
    Transient = 1 << 2,
    Range = 1 << 3,
    Color = 1 << 4,
    FilePick = 1 << 5,
    AssetRef = 1 << 6,
    Category = 1 << 7,
    // Replication-eligibility metadata. Marks a property as eligible to enter a
    // replication schema. core NEVER interprets this bit — it is stored opaque and
    // read by the networking layer, exactly like AssetRef (resource layer)
    // or Color (editor layer). It is binary, parameter-free static eligibility;
    // replication *policy* (interpolation/prediction/compression/owner visibility)
    // is deliberately NOT modeled here and belongs to a future networking
    // ReplicationPropertyPolicy.
    Replicated = 1 << 8,
};

enum class PropertyAccessKind : std::uint8_t {
    None,
    OffsetTrivialCopy,
    Callback,
};

using PropertyGetter = Result<void> (*)(const void* object, void* outValue);
using PropertySetter = Result<void> (*)(void* object, const void* value);

struct PropertyAccessor {
    PropertyAccessKind kind = PropertyAccessKind::None;
    PropertyGetter getter = nullptr;
    PropertySetter setter = nullptr;
};

constexpr PropertyHints operator|(PropertyHints a, PropertyHints b) {
    return static_cast<PropertyHints>(static_cast<std::underlying_type_t<PropertyHints>>(a) |
                                      static_cast<std::underlying_type_t<PropertyHints>>(b));
}

constexpr PropertyHints operator&(PropertyHints a, PropertyHints b) {
    return static_cast<PropertyHints>(static_cast<std::underlying_type_t<PropertyHints>>(a) &
                                      static_cast<std::underlying_type_t<PropertyHints>>(b));
}

constexpr PropertyHints& operator|=(PropertyHints& a, PropertyHints b) {
    a = a | b;
    return a;
}

constexpr PropertyHints& operator&=(PropertyHints& a, PropertyHints b) {
    a = a & b;
    return a;
}

struct PropertyInfo {
    std::string name{};
    std::size_t offset = 0;
    std::size_t size = 0;
    std::uint64_t typeHash = 0;
    PropertyType type = PropertyType::Unknown;
    // Meaningful for PropertyType::Array. Unknown for every other property type.
    PropertyType elementType = PropertyType::Unknown;
    PropertyHints hints = PropertyHints::None;
    std::uint32_t version = 1;
    PropertyAccessor access{};

    // For PropertyType::Enum only: stable hash of the EnumTypeDesc describing the
    // enumerator names/values. Zero for non-enum properties. Lets a read-only
    // inspector resolve the stored underlying integer to a human-readable name
    // via TypeRegistry::GetEnumType, instead of treating it as an unlabeled int.
    std::uint64_t enumHash = 0;

    [[nodiscard]] auto HasHint(PropertyHints hint) const noexcept -> bool;
    [[nodiscard]] auto IsVisible() const noexcept -> bool;
    [[nodiscard]] auto CanWrite() const noexcept -> bool;
    [[nodiscard]] auto ShouldSerialize() const noexcept -> bool;
    [[nodiscard]] auto CopyValue(const void* object, void* outValue) const -> Result<void>;
    [[nodiscard]] auto SetRawValue(void* object, const void* value) const -> Result<void>;

    template <typename T> [[nodiscard]] auto GetValue(const void* object) const -> Result<T> {
        if (sizeof(T) != size) {
            return Result<T>::Err(ErrorCode::InvalidData, "PropertyInfo::GetValue size mismatch",
                                  duct::ErrorSubsystem::Core);
        }

        T value{};
        auto result = CopyValue(object, &value);
        if (result.IsErr()) {
            return Result<T>::Err(std::move(result).TakeError());
        }
        return Result<T>::Ok(std::move(value));
    }

    template <typename T>
    [[nodiscard]] auto SetValue(void* object, const T& value) const -> Result<void> {
        if (sizeof(T) != size) {
            return Result<void>::Err(ErrorCode::InvalidData, "PropertyInfo::SetValue size mismatch",
                                     duct::ErrorSubsystem::Core);
        }
        return SetRawValue(object, &value);
    }
};

struct ComponentTypeDesc {
    std::uint64_t typeHash = 0;
    std::string typeName{};
    bool hasStableTypeName = false;
    std::size_t size = 0;
    std::size_t alignment = 0;
    std::uint32_t schemaVersion = 1;
    std::vector<PropertyInfo> properties{};
};

[[nodiscard]] constexpr auto EnumRawValueMask(std::size_t underlyingSize) noexcept
    -> std::uint64_t {
    switch (underlyingSize) {
    case 1:
        return 0xFFULL;
    case 2:
        return 0xFFFFULL;
    case 4:
        return 0xFFFFFFFFULL;
    case 8:
        return ~std::uint64_t{0};
    default:
        return 0;
    }
}

[[nodiscard]] constexpr auto CanonicalizeEnumRawValue(std::uint64_t rawValue,
                                                      std::size_t underlyingSize) noexcept
    -> std::uint64_t {
    return rawValue & EnumRawValueMask(underlyingSize);
}

template <typename Enum>
[[nodiscard]] constexpr auto MakeEnumRawValue(Enum value) noexcept -> std::uint64_t {
    static_assert(std::is_enum_v<Enum>, "MakeEnumRawValue requires an enum type");
    using Underlying = std::underlying_type_t<Enum>;
    return CanonicalizeEnumRawValue(static_cast<std::uint64_t>(static_cast<Underlying>(value)),
                                    sizeof(Underlying));
}

struct EnumValueInfo {
    std::string name{};
    std::uint64_t rawValue = 0;
};

struct EnumTypeDesc {
    std::uint64_t enumHash = 0;
    std::string enumName{};
    bool isFlags = false;
    std::size_t underlyingSize = 0;
    bool underlyingIsSigned = false;
    std::vector<EnumValueInfo> values{};

    [[nodiscard]] auto GetRawValue(std::string_view valueName) const -> Result<std::uint64_t>;
    [[nodiscard]] auto GetName(std::uint64_t rawValue) const -> Result<std::string_view>;
};

template <typename Owner, typename Field, Field Owner::* Member>
[[nodiscard]] auto ReadMemberProperty(const void* object, void* outValue) -> Result<void> {
    if (object == nullptr || outValue == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Property getter received null pointer",
                                 duct::ErrorSubsystem::Core);
    }

    const auto* typedObject = static_cast<const Owner*>(object);
    if constexpr (std::is_enum_v<Field>) {
        // Reflection passes the underlying bytes (not necessarily an enum object).
        std::memcpy(outValue, &(typedObject->*Member), sizeof(Field));
    } else {
        *static_cast<Field*>(outValue) = typedObject->*Member;
    }
    return Result<void>::Ok();
}

template <typename Owner, typename Field, Field Owner::* Member>
[[nodiscard]] auto WriteMemberProperty(void* object, const void* value) -> Result<void> {
    if (object == nullptr || value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Property setter received null pointer",
                                 duct::ErrorSubsystem::Core);
    }

    auto* typedObject = static_cast<Owner*>(object);
    if constexpr (std::is_enum_v<Field>) {
        std::memcpy(&(typedObject->*Member), value, sizeof(Field));
    } else {
        typedObject->*Member = *static_cast<const Field*>(value);
    }
    return Result<void>::Ok();
}

template <typename Owner, typename Field, Field Owner::* Member>
[[nodiscard]] constexpr auto MakePropertyAccessor() noexcept -> PropertyAccessor {
    constexpr PropertyAccessKind kKind =
        (std::is_standard_layout_v<Owner> && (std::is_arithmetic_v<Field> || std::is_enum_v<Field>))
            ? PropertyAccessKind::OffsetTrivialCopy
            : PropertyAccessKind::Callback;
    if constexpr (kKind == PropertyAccessKind::OffsetTrivialCopy) {
        return PropertyAccessor{
            .kind = kKind,
        };
    } else {
        return PropertyAccessor{
            .kind = kKind,
            .getter = &ReadMemberProperty<Owner, Field, Member>,
            .setter = &WriteMemberProperty<Owner, Field, Member>,
        };
    }
}

class TypeRegistry {
  public:
    [[nodiscard]] auto RegisterComponent(ComponentTypeDesc desc) -> Result<void>;
    [[nodiscard]] auto RegisterEnum(EnumTypeDesc desc) -> Result<void>;

    [[nodiscard]] auto GetComponentType(std::uint64_t typeHash) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;

    [[nodiscard]] auto GetComponentType(std::string_view typeName) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;

    [[nodiscard]] auto GetEnumType(std::uint64_t enumHash) const
        -> Result<std::reference_wrapper<const EnumTypeDesc>>;

    [[nodiscard]] auto GetEnumType(std::string_view enumName) const
        -> Result<std::reference_wrapper<const EnumTypeDesc>>;

    [[nodiscard]] auto ValidateStoredTypeIdentity(std::uint64_t storedTypeHash,
                                                  std::string_view storedTypeName) const
        -> Result<void>;

    void ForEachComponent(const std::function<void(const ComponentTypeDesc&)>& callback) const;

    void Clear();

    [[nodiscard]] auto GetCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetEnumCount() const noexcept -> std::size_t;

  private:
    std::unordered_map<std::uint64_t, ComponentTypeDesc> entries_;
    std::unordered_map<std::string, std::uint64_t> nameIndex_;
    std::unordered_map<std::uint64_t, EnumTypeDesc> enumEntries_;
    std::unordered_map<std::string, std::uint64_t> enumNameIndex_;
};

} // namespace duct::core
