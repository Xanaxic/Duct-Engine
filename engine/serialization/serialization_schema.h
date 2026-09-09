#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"

#include <cstdint>

namespace duct::serial {

enum class SchemaKind : std::uint8_t {
    Persistent,
    Transient,
    TestOnly,
};

[[nodiscard]] auto ValidateSchema(const duct::core::ComponentTypeDesc& desc,
                                               SchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateSchema(const duct::core::ComponentTypeDesc& desc,
                                               SchemaKind schemaKind,
                                               const duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                                                const duct::core::PropertyInfo& property,
                                                SchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                                                const duct::core::PropertyInfo& property,
                                                SchemaKind schemaKind,
                                                const duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

} // namespace duct::serial
