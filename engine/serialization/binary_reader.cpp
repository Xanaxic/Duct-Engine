#include "binary_reader.h"
#include "binary_writer.h"

#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/serialization/serialization_enum_utils.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

namespace duct::serial {

namespace {
template <typename T>
auto ApplyDecodedProperty(const duct::core::PropertyInfo& prop, void* object, const T& value)
    -> duct::Result<void> {
    if (object == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "ApplyDecodedProperty: object must not be null",
                                       duct::ErrorSubsystem::Serialization);
    }

    switch (prop.access.kind) {
    case duct::core::PropertyAccessKind::OffsetTrivialCopy: {
        if (prop.size < sizeof(T)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Property storage is smaller than decoded value",
                                           duct::ErrorSubsystem::Serialization);
        }
        auto* propertyBuffer = static_cast<std::byte*>(object) + prop.offset;
        if constexpr (std::is_trivially_copyable_v<T>) {
            std::memcpy(propertyBuffer, &value, sizeof(T));
        } else {
            *reinterpret_cast<T*>(propertyBuffer) = value;
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyAccessKind::Callback:
        if (prop.access.setter == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Property setter is not registered",
                                           duct::ErrorSubsystem::Serialization);
        }
        return prop.access.setter(object, &value);
    case duct::core::PropertyAccessKind::None:
        break;
    }

    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                   "Property accessor is not registered",
                                   duct::ErrorSubsystem::Serialization);
}

inline constexpr std::size_t kMinTypeEntrySize = sizeof(std::uint64_t) + sizeof(std::uint16_t);
inline constexpr std::size_t kObjectCountSize = sizeof(std::uint32_t);
inline constexpr std::size_t kChecksumSize = sizeof(std::uint64_t);

[[nodiscard]] auto HeaderReservedBytesAreZero(const BinaryHeader& header) noexcept -> bool {
    for (std::byte value : header.reserved) {
        if (value != std::byte{0}) {
            return false;
        }
    }
    return true;
}
} // namespace

class BinaryReader::Impl {
  public:
    duct::core::TypeRegistry& registry;
    std::span<const std::byte> data;
    std::vector<TypeEntry> typeTable;
    std::uint32_t objectCount = 0;
    std::size_t dataSectionOffset = 0;
    std::size_t dataSectionEndOffset = 0;
    std::size_t currentObjectIndex = 0;
    std::size_t nextObjectOffset = 0;

    explicit Impl(duct::core::TypeRegistry& r) : registry(r) {}
};

BinaryReader::BinaryReader(duct::core::TypeRegistry& registry)
    : impl_(std::make_unique<Impl>(registry)) {}

BinaryReader::~BinaryReader() = default;

auto BinaryReader::BeginDocument(std::span<const std::byte> data) -> duct::Result<void> {
    if (data.size() < sizeof(BinaryHeader)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for binary header",
                                       duct::ErrorSubsystem::Serialization);
    }

    impl_->data = data;
    impl_->typeTable.clear();
    impl_->objectCount = 0;
    impl_->currentObjectIndex = 0;

    // Avoid potential alignment UB: data is a byte span (byte-aligned).
    BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));

    if (header.magic != kBinaryMagic) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Invalid magic number",
                                       duct::ErrorSubsystem::Serialization);
    }
    // Only accept the current format version. v1 used an additive checksum (weak, cannot detect
    // reordering); v2+ uses CRC-32/ISO-HDLC. A v1 file must not silently pass CRC validation.
    if (header.version != kBinaryFormatVersion) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "Binary format version mismatch: only v2 is supported",
                                       duct::ErrorSubsystem::Serialization);
    }
    if (header.flags != 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported binary header flags",
                                       duct::ErrorSubsystem::Serialization);
    }
    if (!HeaderReservedBytesAreZero(header)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Binary header reserved bytes must be zero",
                                       duct::ErrorSubsystem::Serialization);
    }

    if (data.size() <
        sizeof(BinaryHeader) + sizeof(std::uint32_t) + kObjectCountSize + kChecksumSize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for type table, object count, and checksum",
                                       duct::ErrorSubsystem::Serialization);
    }

    const std::size_t typeTableLimit = data.size() - kObjectCountSize - kChecksumSize;
    ReadCursor typeCursor{sizeof(BinaryHeader), typeTableLimit};

    auto tcRes = ReadU32(typeCursor);
    if (tcRes.IsErr())
        return duct::Result<void>::Err(std::move(tcRes).TakeError());
    auto typeCount = tcRes.Unwrap();

    const auto bytesAvailableForTypeTable = typeCursor.limit - typeCursor.offset;
    if (typeCount > bytesAvailableForTypeTable / kMinTypeEntrySize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Type table count exceeds available data",
                                       duct::ErrorSubsystem::Serialization);
    }

    impl_->typeTable.resize(typeCount);
    for (std::uint32_t i = 0; i < typeCount; ++i) {
        auto hashRes = ReadU64(typeCursor);
        if (hashRes.IsErr())
            return duct::Result<void>::Err(std::move(hashRes).TakeError());

        auto nameLenRes = ReadU16(typeCursor);
        if (nameLenRes.IsErr())
            return duct::Result<void>::Err(std::move(nameLenRes).TakeError());

        auto nameLen = nameLenRes.Unwrap();
        if (nameLen > typeCursor.limit - typeCursor.offset) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Type name extends beyond data boundary",
                                           duct::ErrorSubsystem::Serialization);
        }

        std::string name(reinterpret_cast<const char*>(data.data() + typeCursor.offset), nameLen);
        typeCursor.offset += nameLen;
        impl_->typeTable[i] = {hashRes.Unwrap(), std::move(name)};
    }

    ReadCursor objectCountCursor{typeCursor.offset, data.size() - kChecksumSize};
    auto ocRes = ReadU32(objectCountCursor);
    if (ocRes.IsErr())
        return duct::Result<void>::Err(std::move(ocRes).TakeError());
    impl_->objectCount = ocRes.Unwrap();

    impl_->dataSectionOffset = objectCountCursor.offset;
    impl_->dataSectionEndOffset = data.size() - kChecksumSize;
    impl_->nextObjectOffset = objectCountCursor.offset;
    return duct::Result<void>::Ok();
}

auto BinaryReader::ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash)
    -> duct::Result<void> {
    return ReadObject(objectBuffer, expectedTypeHash, SchemaKind::Persistent);
}

auto BinaryReader::ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash,
                              SchemaKind schemaKind) -> duct::Result<void> {
    if (objectBuffer == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "ReadObject: objectBuffer must not be null",
                                       duct::ErrorSubsystem::Serialization);
    }
    if (impl_->currentObjectIndex >= impl_->objectCount) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "ReadObject: no more objects",
                                       duct::ErrorSubsystem::Serialization);
    }

    ReadCursor objectCursor{impl_->nextObjectOffset, impl_->dataSectionEndOffset};
    constexpr std::size_t kObjectHeaderSize =
        sizeof(std::uint16_t) + sizeof(std::uint16_t) + sizeof(std::uint32_t);
    if (objectCursor.offset > objectCursor.limit ||
        objectCursor.limit - objectCursor.offset < kObjectHeaderSize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Object header extends beyond data section",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto tiRes = ReadU16(objectCursor);
    if (tiRes.IsErr())
        return duct::Result<void>::Err(std::move(tiRes).TakeError());
    auto typeIndex = tiRes.Unwrap();

    if (typeIndex >= impl_->typeTable.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Invalid type index in object",
                                       duct::ErrorSubsystem::Serialization);
    }

    const auto& typeEntry = impl_->typeTable[typeIndex];

    auto identityResult =
        impl_->registry.ValidateStoredTypeIdentity(typeEntry.typeHash, typeEntry.typeName);
    if (identityResult.IsErr()) {
        return identityResult;
    }

    auto typeResult = impl_->registry.GetComponentType(typeEntry.typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                       "Object type not registered in TypeRegistry",
                                       duct::ErrorSubsystem::Serialization);
    }
    const auto& typeDesc = typeResult.Unwrap().get();

    auto schemaResult = ValidateSchema(typeDesc, schemaKind, impl_->registry);
    if (schemaResult.IsErr()) {
        return schemaResult;
    }

    if (typeEntry.typeHash != expectedTypeHash) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeMismatch,
                                       "Type hash does not match expected",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto ssvRes = ReadU16(objectCursor);
    if (ssvRes.IsErr())
        return duct::Result<void>::Err(std::move(ssvRes).TakeError());
    auto storedSchemaVersion = ssvRes.Unwrap();

    if (storedSchemaVersion > typeDesc.schemaVersion) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "Stored schema version is newer than registered",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto dsRes = ReadU32(objectCursor);
    if (dsRes.IsErr())
        return duct::Result<void>::Err(std::move(dsRes).TakeError());
    auto declaredDataSize = dsRes.Unwrap();

    auto payloadStart = objectCursor.offset;
    if (declaredDataSize > impl_->dataSectionEndOffset - payloadStart) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Object payload extends beyond data",
                                       duct::ErrorSubsystem::Serialization);
    }
    auto payloadEnd = payloadStart + declaredDataSize;

    auto shouldReadProperty = [storedSchemaVersion,
                               schemaKind](const duct::core::PropertyInfo& prop) {
        return prop.version <= storedSchemaVersion &&
               (schemaKind != SchemaKind::Persistent ||
                (prop.hints & duct::core::PropertyHints::Transient) !=
                    duct::core::PropertyHints::Transient);
    };

    ReadCursor validationCursor{payloadStart, payloadEnd};
    for (const auto& prop : typeDesc.properties) {
        if (shouldReadProperty(prop)) {
            auto skipRes = SkipPropertyValue(prop, validationCursor);
            if (skipRes.IsErr())
                return skipRes;
        }
    }

    if (validationCursor.offset != payloadEnd) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Property data size mismatch with declared dataSize",
                                       duct::ErrorSubsystem::Serialization);
    }

    ReadCursor payloadCursor{payloadStart, payloadEnd};
    for (const auto& prop : typeDesc.properties) {
        if (shouldReadProperty(prop)) {
            auto readRes = ReadPropertyValue(prop, objectBuffer, payloadCursor);
            if (readRes.IsErr())
                return readRes;
        }
    }

    if (payloadCursor.offset != payloadEnd) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Property data size mismatch with declared dataSize",
                                       duct::ErrorSubsystem::Serialization);
    }

    impl_->nextObjectOffset = payloadCursor.offset;
    ++impl_->currentObjectIndex;
    return duct::Result<void>::Ok();
}

auto BinaryReader::GetObjectCount() const -> std::uint32_t {
    return impl_->objectCount;
}

auto BinaryReader::ValidateChecksum() const -> duct::Result<void> {
    if (impl_->data.size() < sizeof(BinaryHeader) + 8) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for checksum validation",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto footerOffset = impl_->data.size() - 8;
    std::uint64_t storedChecksum = 0;
    for (int i = 0; i < 8; ++i) {
        storedChecksum |= static_cast<std::uint64_t>(impl_->data[footerOffset + i]) << (i * 8);
    }

    // CRC-32/ISO-HDLC over all bytes after the header (type table + object count + object data).
    // Stored as uint64 with high 32 bits zero; only the low 32 bits carry the CRC value.
    const auto computedCrc = duct::core::Crc32(impl_->data.data() + sizeof(BinaryHeader),
                                               footerOffset - sizeof(BinaryHeader));
    const std::uint64_t computedChecksum = static_cast<std::uint64_t>(computedCrc);

    if (computedChecksum != storedChecksum) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Checksum validation failed",
                                       duct::ErrorSubsystem::Serialization);
    }
    return duct::Result<void>::Ok();
}

auto BinaryReader::HasReadAllObjects() const noexcept -> bool {
    return impl_->currentObjectIndex == impl_->objectCount &&
           impl_->nextObjectOffset == impl_->dataSectionEndOffset;
}

// ── Private read helpers ──

auto BinaryReader::ReadU32(BinaryReader::ReadCursor& cursor) const -> duct::Result<std::uint32_t> {
    constexpr std::size_t kByteCount = sizeof(std::uint32_t);
    if (cursor.offset > cursor.limit || cursor.limit - cursor.offset < kByteCount) {
        return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary",
                                                duct::ErrorSubsystem::Serialization);
    }
    std::uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
        val |= static_cast<std::uint32_t>(impl_->data[cursor.offset + i]) << (i * 8);
    }
    cursor.offset += kByteCount;
    return duct::Result<std::uint32_t>::Ok(val);
}

auto BinaryReader::ReadU64(BinaryReader::ReadCursor& cursor) const -> duct::Result<std::uint64_t> {
    constexpr std::size_t kByteCount = sizeof(std::uint64_t);
    if (cursor.offset > cursor.limit || cursor.limit - cursor.offset < kByteCount) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary",
                                                duct::ErrorSubsystem::Serialization);
    }
    std::uint64_t val = 0;
    for (int i = 0; i < 8; ++i) {
        val |= static_cast<std::uint64_t>(impl_->data[cursor.offset + i]) << (i * 8);
    }
    cursor.offset += kByteCount;
    return duct::Result<std::uint64_t>::Ok(val);
}

auto BinaryReader::ReadU16(BinaryReader::ReadCursor& cursor) const -> duct::Result<std::uint16_t> {
    constexpr std::size_t kByteCount = sizeof(std::uint16_t);
    if (cursor.offset > cursor.limit || cursor.limit - cursor.offset < kByteCount) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary",
                                                duct::ErrorSubsystem::Serialization);
    }
    std::uint16_t val = static_cast<std::uint16_t>(impl_->data[cursor.offset]) |
                        (static_cast<std::uint16_t>(impl_->data[cursor.offset + 1]) << 8);
    cursor.offset += kByteCount;
    return duct::Result<std::uint16_t>::Ok(val);
}

auto BinaryReader::ReadByte(BinaryReader::ReadCursor& cursor) const -> duct::Result<std::byte> {
    if (cursor.offset >= cursor.limit) {
        return duct::Result<std::byte>::Err(duct::ErrorCode::InvalidData,
                                            "Read beyond data boundary",
                                            duct::ErrorSubsystem::Serialization);
    }
    return duct::Result<std::byte>::Ok(impl_->data[cursor.offset++]);
}

auto BinaryReader::SkipBytes(BinaryReader::ReadCursor& cursor, std::size_t byteCount) const
    -> duct::Result<void> {
    if (cursor.offset > cursor.limit || cursor.limit - cursor.offset < byteCount) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Read beyond data boundary",
                                       duct::ErrorSubsystem::Serialization);
    }
    cursor.offset += byteCount;
    return duct::Result<void>::Ok();
}

auto BinaryReader::SkipPropertyValue(const duct::core::PropertyInfo& prop,
                                     BinaryReader::ReadCursor& cursor) const -> duct::Result<void> {
    // Scans the payload of the current schema without decoding. Every branch must consume exactly
    // the same bytes as ReadPropertyValue so the declared dataSize check below stays meaningful.
    if (prop.type == duct::core::PropertyType::String) {
        // Length-prefixed on the wire: u32 byte count followed by raw bytes; the codec-width
        // table has no fixed width for String.
        auto lenRes = ReadU32(cursor);
        if (lenRes.IsErr())
            return duct::Result<void>::Err(std::move(lenRes).TakeError());
        const auto len = lenRes.Unwrap();
        if (len > cursor.limit - cursor.offset) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "String length exceeds data boundary",
                                           duct::ErrorSubsystem::Serialization);
        }
        cursor.offset += len;
        return duct::Result<void>::Ok();
    }

    if (prop.type == duct::core::PropertyType::Array) {
        if (prop.elementType != duct::core::PropertyType::AssetId) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Array element type is not supported",
                                           duct::ErrorSubsystem::Serialization);
        }
        auto countRes = ReadU32(cursor);
        if (countRes.IsErr()) {
            return duct::Result<void>::Err(std::move(countRes).TakeError());
        }
        const auto count = countRes.Unwrap();
        const auto elementBytes = SerializedCodecWidth(duct::core::PropertyType::AssetId);
        const auto remaining = cursor.limit - cursor.offset;
        if (elementBytes == 0 || count > remaining / elementBytes) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Array count exceeds data boundary",
                                           duct::ErrorSubsystem::Serialization);
        }
        cursor.offset += static_cast<std::size_t>(count) * elementBytes;
        return duct::Result<void>::Ok();
    }

    if (prop.type == duct::core::PropertyType::Enum) {
        // Enum width follows the property's underlying storage, not a type-wide wire width.
        switch (prop.size) {
        case 1:
        case 2:
        case 4:
        case 8:
            return SkipBytes(cursor, prop.size);
        default:
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Unsupported enum storage width in SkipPropertyValue",
                                           duct::ErrorSubsystem::Serialization);
        }
    }

    const auto width = SerializedCodecWidth(prop.type);
    if (width == 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported PropertyType in SkipPropertyValue",
                                       duct::ErrorSubsystem::Serialization);
    }
    return SkipBytes(cursor, width);
}

auto BinaryReader::ReadPropertyValue(const duct::core::PropertyInfo& prop, void* buffer,
                                     BinaryReader::ReadCursor& cursor) const -> duct::Result<void> {
    const auto readAssetId = [this](ReadCursor& assetCursor) -> duct::Result<duct::core::AssetId> {
        duct::core::AssetId id;
        auto hiRes = ReadU64(assetCursor);
        if (hiRes.IsErr()) {
            return duct::Result<duct::core::AssetId>::Err(std::move(hiRes).TakeError());
        }
        id.hi = hiRes.Unwrap();
        auto loRes = ReadU64(assetCursor);
        if (loRes.IsErr()) {
            return duct::Result<duct::core::AssetId>::Err(std::move(loRes).TakeError());
        }
        id.lo = loRes.Unwrap();
        return duct::Result<duct::core::AssetId>::Ok(id);
    };

    switch (prop.type) {
    case duct::core::PropertyType::Bool: {
        auto res = ReadByte(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const bool value = res.Unwrap() != std::byte{0};
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Int8: {
        auto res = ReadByte(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = static_cast<std::int8_t>(res.Unwrap());
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Int16: {
        auto res = ReadU16(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = static_cast<std::int16_t>(res.Unwrap());
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Int32: {
        auto res = ReadU32(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = static_cast<std::int32_t>(res.Unwrap());
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Int64: {
        auto res = ReadU64(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = static_cast<std::int64_t>(res.Unwrap());
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Uint8: {
        auto res = ReadByte(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = static_cast<std::uint8_t>(res.Unwrap());
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Uint16: {
        auto res = ReadU16(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = res.Unwrap();
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Uint32: {
        auto res = ReadU32(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = res.Unwrap();
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Uint64: {
        auto res = ReadU64(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto value = res.Unwrap();
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Float32: {
        auto res = ReadU32(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto bits = res.Unwrap();
        float value = 0.0F;
        std::memcpy(&value, &bits, sizeof(value));
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Float64: {
        auto res = ReadU64(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        const auto bits = res.Unwrap();
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::String: {
        auto lenRes = ReadU32(cursor);
        if (lenRes.IsErr())
            return duct::Result<void>::Err(std::move(lenRes).TakeError());
        auto len = lenRes.Unwrap();
        if (len > cursor.limit - cursor.offset) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "String length exceeds data boundary",
                                           duct::ErrorSubsystem::Serialization);
        }
        std::string value(reinterpret_cast<const char*>(impl_->data.data() + cursor.offset), len);
        cursor.offset += len;
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Float2: {
        std::array<float, 2> values{};
        for (float& value : values) {
            auto res = ReadU32(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto bits = res.Unwrap();
            std::memcpy(&value, &bits, sizeof(value));
        }
        const duct::math::float2 value{values[0], values[1]};
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Float3: {
        std::array<float, 3> values{};
        for (float& value : values) {
            auto res = ReadU32(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto bits = res.Unwrap();
            std::memcpy(&value, &bits, sizeof(value));
        }
        const duct::math::float3 value{values[0], values[1], values[2]};
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Float4: {
        std::array<float, 4> values{};
        for (float& value : values) {
            auto res = ReadU32(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto bits = res.Unwrap();
            std::memcpy(&value, &bits, sizeof(value));
        }
        const duct::math::float4 value{values[0], values[1], values[2], values[3]};
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::Quat: {
        std::array<float, 4> values{};
        for (float& value : values) {
            auto res = ReadU32(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto bits = res.Unwrap();
            std::memcpy(&value, &bits, sizeof(value));
        }
        const duct::math::Quat value{values[0], values[1], values[2], values[3]};
        return ApplyDecodedProperty(prop, buffer, value);
    }
    case duct::core::PropertyType::EntityHandle: {
        auto res = ReadU64(cursor);
        if (res.IsErr())
            return duct::Result<void>::Err(std::move(res).TakeError());
        return ApplyDecodedProperty(prop, buffer, UnpackEntityHandle(res.Unwrap()));
    }
    case duct::core::PropertyType::AssetId: {
        auto id = readAssetId(cursor);
        if (id.IsErr()) {
            return duct::Result<void>::Err(std::move(id).TakeError());
        }
        return ApplyDecodedProperty(prop, buffer, id.Unwrap());
    }
    case duct::core::PropertyType::SceneEntityId: {
        duct::core::SceneEntityId id;
        auto hiRes = ReadU64(cursor);
        if (hiRes.IsErr())
            return duct::Result<void>::Err(std::move(hiRes).TakeError());
        id.hi = hiRes.Unwrap();
        auto loRes = ReadU64(cursor);
        if (loRes.IsErr())
            return duct::Result<void>::Err(std::move(loRes).TakeError());
        id.lo = loRes.Unwrap();
        return ApplyDecodedProperty(prop, buffer, id);
    }
    case duct::core::PropertyType::Array: {
        if (prop.elementType != duct::core::PropertyType::AssetId) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Array element type is not supported",
                                           duct::ErrorSubsystem::Serialization);
        }
        auto countRes = ReadU32(cursor);
        if (countRes.IsErr()) {
            return duct::Result<void>::Err(std::move(countRes).TakeError());
        }
        const auto count = countRes.Unwrap();
        const auto elementBytes = SerializedCodecWidth(duct::core::PropertyType::AssetId);
        const auto remaining = cursor.limit - cursor.offset;
        if (elementBytes == 0 || count > remaining / elementBytes) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Array count exceeds data boundary",
                                           duct::ErrorSubsystem::Serialization);
        }
        std::vector<duct::core::AssetId> ids;
        ids.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            auto id = readAssetId(cursor);
            if (id.IsErr()) {
                return duct::Result<void>::Err(std::move(id).TakeError());
            }
            ids.push_back(id.Unwrap());
        }
        return ApplyDecodedProperty(prop, buffer, ids);
    }
    case duct::core::PropertyType::Enum: {
        if (prop.access.kind != duct::core::PropertyAccessKind::OffsetTrivialCopy) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "PropertyType::Enum requires OffsetTrivialCopy underlying storage",
                duct::ErrorSubsystem::Serialization);
        }
        switch (prop.size) {
        case 1: {
            auto res = ReadByte(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto value = static_cast<std::uint8_t>(res.Unwrap());
            auto enumResult = detail::ValidateRegisteredEnumRawValue(impl_->registry, prop, value,
                                                                     "ReadPropertyValue");
            if (enumResult.IsErr())
                return enumResult;
            return ApplyDecodedProperty(prop, buffer, value);
        }
        case 2: {
            auto res = ReadU16(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto value = res.Unwrap();
            auto enumResult = detail::ValidateRegisteredEnumRawValue(impl_->registry, prop, value,
                                                                     "ReadPropertyValue");
            if (enumResult.IsErr())
                return enumResult;
            return ApplyDecodedProperty(prop, buffer, value);
        }
        case 4: {
            auto res = ReadU32(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto value = res.Unwrap();
            auto enumResult = detail::ValidateRegisteredEnumRawValue(impl_->registry, prop, value,
                                                                     "ReadPropertyValue");
            if (enumResult.IsErr())
                return enumResult;
            return ApplyDecodedProperty(prop, buffer, value);
        }
        case 8: {
            auto res = ReadU64(cursor);
            if (res.IsErr())
                return duct::Result<void>::Err(std::move(res).TakeError());
            const auto value = res.Unwrap();
            auto enumResult = detail::ValidateRegisteredEnumRawValue(impl_->registry, prop, value,
                                                                     "ReadPropertyValue");
            if (enumResult.IsErr())
                return enumResult;
            return ApplyDecodedProperty(prop, buffer, value);
        }
        default:
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Unsupported enum storage width in ReadPropertyValue",
                                           duct::ErrorSubsystem::Serialization);
        }
    }
    default:
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported PropertyType in ReadPropertyValue",
                                       duct::ErrorSubsystem::Serialization);
    }
}

} // namespace duct::serial
