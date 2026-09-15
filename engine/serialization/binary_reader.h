#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/serialization/serialization_schema.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace duct::serial {

class BinaryReader {
  public:
    explicit BinaryReader(duct::core::TypeRegistry& registry);
    ~BinaryReader();

    [[nodiscard]] auto BeginDocument(std::span<const std::byte> data) -> duct::Result<void>;

    [[nodiscard]] auto ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash)
        -> duct::Result<void>;

    [[nodiscard]] auto ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash,
                                  SchemaKind schemaKind) -> duct::Result<void>;

    [[nodiscard]] auto GetObjectCount() const -> std::uint32_t;

    [[nodiscard]] auto ValidateChecksum() const -> duct::Result<void>;

    [[nodiscard]] auto HasReadAllObjects() const noexcept -> bool;

  private:
    struct ReadCursor {
        std::size_t offset = 0;
        std::size_t limit = 0;
    };

    [[nodiscard]] auto ReadU32(ReadCursor& cursor) const -> duct::Result<std::uint32_t>;
    [[nodiscard]] auto ReadU64(ReadCursor& cursor) const -> duct::Result<std::uint64_t>;
    [[nodiscard]] auto ReadU16(ReadCursor& cursor) const -> duct::Result<std::uint16_t>;
    [[nodiscard]] auto ReadByte(ReadCursor& cursor) const -> duct::Result<std::byte>;

    [[nodiscard]] auto SkipBytes(ReadCursor& cursor, std::size_t byteCount) const
        -> duct::Result<void>;

    [[nodiscard]] auto SkipPropertyValue(const duct::core::PropertyInfo& prop,
                                         ReadCursor& cursor) const -> duct::Result<void>;

    [[nodiscard]] auto ReadPropertyValue(const duct::core::PropertyInfo& prop, void* objectBuffer,
                                         ReadCursor& cursor) const -> duct::Result<void>;

    struct TypeEntry {
        std::uint64_t typeHash = 0;
        std::string typeName;
    };

    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::serial
