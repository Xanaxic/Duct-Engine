#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/reflection/type_registry.h"

#include <cstddef>
#include <cstdint>

namespace duct::serial {

enum class SchemaKind : std::uint8_t {
    Persistent,
    Transient,
    TestOnly,
};

/// Wire-format width in bytes one property value occupies in the binary stream, or 0 when the
/// width is not fixed by the type (`String` is length-prefixed, `Enum` follows its property
/// storage width, unsupported types have no codec). `BinaryReader::SkipPropertyValue` uses this to
/// scan the payload of the current schema and to verify the object's declared `dataSize`; changing
/// a value here is a wire-format change. Memory widths used to validate `PropertyInfo::size` are a
/// separate concern and must not be derived from this table.
[[nodiscard]] auto SerializedCodecWidth(duct::core::PropertyType type) noexcept -> std::size_t;

/// Binary codec for `EntityHandle`: u64 with the low 32 bits carrying the index and the high
/// 32 bits the generation. Used by writer and reader so the layout is defined once; this codec is
/// only reachable through non-persistent schemas because persistent schemas reject runtime handles.
[[nodiscard]] constexpr auto PackEntityHandle(duct::ecs::EntityHandle handle) noexcept
    -> std::uint64_t {
    return (static_cast<std::uint64_t>(handle.generation) << 32U) | handle.index;
}

[[nodiscard]] constexpr auto UnpackEntityHandle(std::uint64_t packed) noexcept
    -> duct::ecs::EntityHandle {
    return duct::ecs::EntityHandle{
        .index = static_cast<std::uint32_t>(packed & 0xFFFFFFFFU),
        .generation = static_cast<std::uint32_t>((packed >> 32U) & 0xFFFFFFFFU),
    };
}

[[nodiscard]] auto ValidateSchema(const duct::core::ComponentTypeDesc& desc, SchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateSchema(const duct::core::ComponentTypeDesc& desc, SchemaKind schemaKind,
                                  const duct::core::TypeRegistry& registry) -> duct::Result<void>;

[[nodiscard]] auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                                    const duct::core::PropertyInfo& property, SchemaKind schemaKind)
    -> duct::Result<void>;

[[nodiscard]] auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                                    const duct::core::PropertyInfo& property, SchemaKind schemaKind,
                                    const duct::core::TypeRegistry& registry) -> duct::Result<void>;

} // namespace duct::serial
