#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"

#include <cstdint>

namespace duct::serial {

enum class SerializationSchemaKind : std::uint8_t {
    Persistent,
    Transient,
    TestOnly,
};

[[nodiscard]] auto ValidateSerializationSchema(const duct::core::ComponentTypeDesc& desc,
                                               SerializationSchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateSerializationSchema(const duct::core::ComponentTypeDesc& desc,
                                               SerializationSchemaKind schemaKind,
                                               const duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateSerializableProperty(const duct::core::ComponentTypeDesc& desc,
                                                const duct::core::PropertyInfo& property,
                                                SerializationSchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateSerializableProperty(const duct::core::ComponentTypeDesc& desc,
                                                const duct::core::PropertyInfo& property,
                                                SerializationSchemaKind schemaKind,
                                                const duct::core::TypeRegistry& registry)
    -> duct::Result<void>;

} // namespace duct::serial
