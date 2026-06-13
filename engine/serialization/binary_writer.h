#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/serialization/serialization_schema.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace duct::serial {

// Binary format version history:
//   v1 — initial format; checksum = additive byte sum (weak, cannot detect reordering).
//   v2 — checksum upgraded to CRC-32/ISO-HDLC stored as uint64 (high 32 bits zero).
//         v1 files are explicitly rejected by the reader with ErrorCode::SchemaVersionMismatch.
inline constexpr std::uint32_t kBinaryFormatVersion = 2;
inline constexpr std::uint32_t kBinaryMagic = 0x54435544; // "DUCT" (little-endian)

struct BinaryHeader {
    std::uint32_t magic = kBinaryMagic;
    std::uint32_t version = kBinaryFormatVersion;
    std::uint32_t flags = 0;
    std::byte reserved[20]{};
};

struct BinaryWriterLimits {
    std::uint64_t maxObjectPayloadBytes = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t maxObjectCount = std::numeric_limits<std::uint32_t>::max();
};

class BinaryWriter {
  public:
    explicit BinaryWriter(duct::core::TypeRegistry& registry);
    BinaryWriter(duct::core::TypeRegistry& registry, BinaryWriterLimits limits);
    ~BinaryWriter();

    void BeginDocument();

    [[nodiscard]] auto WriteObject(const void* object, std::uint64_t typeHash)
        -> duct::Result<void>;

    [[nodiscard]] auto WriteObject(const void* object, std::uint64_t typeHash,
                                   SerializationSchemaKind schemaKind) -> duct::Result<void>;

    [[nodiscard]] auto EndDocument() -> duct::Result<std::vector<std::byte>>;

    [[nodiscard]] auto GetLastError() const -> std::optional<duct::ErrorInfo>;

  private:
    void WriteU32(std::uint32_t value);
    void WriteU64(std::uint64_t value);
    void WriteU16(std::uint16_t value);
    void WriteBytes(const void* data, std::size_t size);

    [[nodiscard]] auto WritePropertyValue(const duct::core::PropertyInfo& prop, const void* object)
        -> duct::Result<void>;

    [[nodiscard]] auto EnsureTypeRegistered(std::uint64_t typeHash) -> duct::Result<std::uint16_t>;

    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::serial
