#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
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
    PropertyHints hints = PropertyHints::None;
    std::uint32_t version = 1;
};

struct ComponentTypeDesc {
    std::uint64_t typeHash = 0;
    std::string typeName{};
    std::size_t size = 0;
    std::size_t alignment = 0;
    std::uint32_t schemaVersion = 1;
    std::vector<PropertyInfo> properties{};
};

class TypeRegistry {
  public:
    [[nodiscard]] auto RegisterComponent(ComponentTypeDesc desc) -> Result<void>;

    [[nodiscard]] auto GetComponentType(std::uint64_t typeHash) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;

    [[nodiscard]] auto GetComponentType(std::string_view typeName) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;

    void ForEachComponent(const std::function<void(const ComponentTypeDesc&)>& callback) const;

    auto Clear() -> void;

    [[nodiscard]] auto GetCount() const noexcept -> std::size_t;

  private:
    std::unordered_map<std::uint64_t, ComponentTypeDesc> entries_;
    std::unordered_map<std::string, std::uint64_t> nameIndex_;
};

} // namespace duct::core
