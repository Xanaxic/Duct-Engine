#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct {
namespace core {

struct PropertyInfo {
    std::string name;
    std::size_t offset = 0;      // byte offset within component struct
    std::size_t size = 0;        // size of this property in bytes
    std::uint64_t typeHash = 0;  // hash of property's type
};

struct ComponentTypeDesc {
    std::uint64_t typeHash = 0;  // hash of the type name
    std::string typeName;        // e.g., "duct::TransformComponent"
    std::size_t size = 0;        // sizeof(ComponentType)
    std::size_t alignment = 0;   // alignof(ComponentType)
    std::vector<PropertyInfo> properties;
};

class TypeRegistry {
public:
    // Register a component type. Returns error if typeHash or typeName already exists.
    [[nodiscard]] auto RegisterComponent(ComponentTypeDesc desc) -> Result<void>;

    // Lookup by hash. Returns nullptr if not found.
    [[nodiscard]] auto GetComponentType(std::uint64_t typeHash) const -> const ComponentTypeDesc*;

    // Lookup by name. Returns nullptr if not found.
    [[nodiscard]] auto GetComponentType(std::string_view typeName) const -> const ComponentTypeDesc*;

    // Remove all registered types.
    auto Clear() -> void;

    // Number of registered types.
    [[nodiscard]] auto GetCount() const noexcept -> std::size_t;

private:
    std::unordered_map<std::uint64_t, ComponentTypeDesc> entries_;
    std::unordered_map<std::string, std::uint64_t> nameIndex_;
};

} // namespace core
} // namespace duct
