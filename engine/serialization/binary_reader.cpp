#include "binary_reader.h"
#include "binary_writer.h"

#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace duct::serial {

namespace {
template <typename T> auto AsVoidErr(const duct::Result<T>& r) -> duct::Result<void> {
    return duct::Result<void>::Err(r.GetError(), std::string(r.GetMessage()));
}

inline constexpr std::size_t kMinTypeEntrySize = sizeof(std::uint64_t) + sizeof(std::uint16_t);
inline constexpr std::size_t kObjectCountSize = sizeof(std::uint32_t);
inline constexpr std::size_t kChecksumSize = sizeof(std::uint64_t);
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
                                       "Data too small for binary header");
    }

    impl_->data = data;
    impl_->typeTable.clear();
    impl_->objectCount = 0;
    impl_->currentObjectIndex = 0;

    // Avoid potential alignment UB: data is a byte span (byte-aligned).
    BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));

    if (header.magic != kBinaryMagic) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Invalid magic number");
    }
    // Only accept the current format version. v1 used an additive checksum (weak, cannot detect
    // reordering); v2+ uses CRC-32/ISO-HDLC. A v1 file must not silently pass CRC validation.
    if (header.version != kBinaryFormatVersion) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "Binary format version mismatch: only v2 is supported");
    }

    std::size_t offset = sizeof(BinaryHeader);

    auto tcRes = ReadU32(offset);
    if (tcRes.IsErr())
        return AsVoidErr(tcRes);
    auto typeCount = tcRes.Unwrap();

    if (data.size() < offset + kObjectCountSize + kChecksumSize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for object count and checksum");
    }

    const auto bytesAvailableForTypeTable = data.size() - offset - kObjectCountSize - kChecksumSize;
    if (typeCount > bytesAvailableForTypeTable / kMinTypeEntrySize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Type table count exceeds available data");
    }

    impl_->typeTable.resize(typeCount);
    for (std::uint32_t i = 0; i < typeCount; ++i) {
        auto hashRes = ReadU64(offset);
        if (hashRes.IsErr())
            return AsVoidErr(hashRes);

        auto nameLenRes = ReadU16(offset);
        if (nameLenRes.IsErr())
            return AsVoidErr(nameLenRes);

        auto nameLen = nameLenRes.Unwrap();
        if (offset + nameLen > data.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Type name extends beyond data boundary");
        }

        std::string name(reinterpret_cast<const char*>(data.data() + offset), nameLen);
        offset += nameLen;
        impl_->typeTable[i] = {hashRes.Unwrap(), std::move(name)};
    }

    auto ocRes = ReadU32(offset);
    if (ocRes.IsErr())
        return AsVoidErr(ocRes);
    impl_->objectCount = ocRes.Unwrap();

    impl_->dataSectionOffset = offset;
    impl_->dataSectionEndOffset = data.size() - kChecksumSize;
    impl_->nextObjectOffset = offset;
    return duct::Result<void>::Ok();
}

auto BinaryReader::ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash)
    -> duct::Result<void> {
    return ReadObject(objectBuffer, expectedTypeHash, SerializationSchemaKind::Persistent);
}

auto BinaryReader::ReadObject(void* objectBuffer, std::uint64_t expectedTypeHash,
                              SerializationSchemaKind schemaKind) -> duct::Result<void> {
    if (objectBuffer == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "ReadObject: objectBuffer must not be null");
    }
    if (impl_->currentObjectIndex >= impl_->objectCount) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "ReadObject: no more objects");
    }

    auto offset = impl_->nextObjectOffset;
    if (offset + sizeof(std::uint16_t) + sizeof(std::uint16_t) + sizeof(std::uint32_t) >
        impl_->dataSectionEndOffset) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Object header extends beyond data section");
    }

    auto tiRes = ReadU16(offset);
    if (tiRes.IsErr())
        return AsVoidErr(tiRes);
    auto typeIndex = tiRes.Unwrap();

    if (typeIndex >= impl_->typeTable.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Invalid type index in object");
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
                                       "Object type not registered in TypeRegistry");
    }
    const auto& typeDesc = typeResult.Unwrap().get();

    auto schemaResult = ValidateSerializationSchema(typeDesc, schemaKind);
    if (schemaResult.IsErr()) {
        return schemaResult;
    }

    if (typeEntry.typeHash != expectedTypeHash) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeMismatch,
                                       "Type hash does not match expected");
    }

    auto ssvRes = ReadU16(offset);
    if (ssvRes.IsErr())
        return AsVoidErr(ssvRes);
    auto storedSchemaVersion = ssvRes.Unwrap();

    if (storedSchemaVersion > typeDesc.schemaVersion) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "Stored schema version is newer than registered");
    }

    auto dsRes = ReadU32(offset);
    if (dsRes.IsErr())
        return AsVoidErr(dsRes);
    auto declaredDataSize = dsRes.Unwrap();

    auto payloadStart = offset;
    auto payloadEnd = payloadStart + declaredDataSize;
    if (payloadEnd > impl_->dataSectionEndOffset) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Object payload extends beyond data");
    }

    for (const auto& prop : typeDesc.properties) {
        if (prop.version <= storedSchemaVersion &&
            (schemaKind != SerializationSchemaKind::Persistent ||
             (prop.hints & duct::core::PropertyHints::Transient) !=
                 duct::core::PropertyHints::Transient)) {
            auto readRes = ReadPropertyValue(prop, objectBuffer, offset, storedSchemaVersion);
            if (readRes.IsErr())
                return readRes;
        }
    }

    if (offset != payloadEnd) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Property data size mismatch with declared dataSize");
    }

    impl_->nextObjectOffset = offset;
    ++impl_->currentObjectIndex;
    return duct::Result<void>::Ok();
}

auto BinaryReader::GetObjectCount() const -> std::uint32_t {
    return impl_->objectCount;
}

auto BinaryReader::ValidateChecksum() const -> duct::Result<void> {
    if (impl_->data.size() < sizeof(BinaryHeader) + 8) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for checksum validation");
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
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Checksum validation failed");
    }
    return duct::Result<void>::Ok();
}

auto BinaryReader::HasReadAllObjects() const noexcept -> bool {
    return impl_->currentObjectIndex == impl_->objectCount &&
           impl_->nextObjectOffset == impl_->dataSectionEndOffset;
}

// ── Private read helpers ──

auto BinaryReader::ReadU32(std::size_t& offset) const -> duct::Result<std::uint32_t> {
    if (offset + 4 > impl_->data.size()) {
        return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary");
    }
    std::uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
        val |= static_cast<std::uint32_t>(impl_->data[offset + i]) << (i * 8);
    }
    offset += 4;
    return duct::Result<std::uint32_t>::Ok(val);
}

auto BinaryReader::ReadU64(std::size_t& offset) const -> duct::Result<std::uint64_t> {
    if (offset + 8 > impl_->data.size()) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary");
    }
    std::uint64_t val = 0;
    for (int i = 0; i < 8; ++i) {
        val |= static_cast<std::uint64_t>(impl_->data[offset + i]) << (i * 8);
    }
    offset += 8;
    return duct::Result<std::uint64_t>::Ok(val);
}

auto BinaryReader::ReadU16(std::size_t& offset) const -> duct::Result<std::uint16_t> {
    if (offset + 2 > impl_->data.size()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Read beyond data boundary");
    }
    std::uint16_t val = static_cast<std::uint16_t>(impl_->data[offset]) |
                        (static_cast<std::uint16_t>(impl_->data[offset + 1]) << 8);
    offset += 2;
    return duct::Result<std::uint16_t>::Ok(val);
}

auto BinaryReader::ReadByte(std::size_t& offset) const -> duct::Result<std::byte> {
    if (offset >= impl_->data.size()) {
        return duct::Result<std::byte>::Err(duct::ErrorCode::InvalidData,
                                            "Read beyond data boundary");
    }
    return duct::Result<std::byte>::Ok(impl_->data[offset++]);
}

auto BinaryReader::ReadPropertyValue(const duct::core::PropertyInfo& prop, void* buffer,
                                     std::size_t& offset,
                                     std::uint32_t /*storedSchemaVersion*/) const
    -> duct::Result<void> {
    auto* propertyBuffer = static_cast<std::byte*>(buffer) + prop.offset;

    switch (prop.type) {
    case duct::core::PropertyType::Bool: {
        auto res = ReadByte(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<bool*>(propertyBuffer) = (res.Unwrap() != std::byte{0});
        break;
    }
    case duct::core::PropertyType::Int8: {
        auto res = ReadByte(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::int8_t*>(propertyBuffer) = static_cast<std::int8_t>(res.Unwrap());
        break;
    }
    case duct::core::PropertyType::Int16: {
        auto res = ReadU16(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::int16_t*>(propertyBuffer) = static_cast<std::int16_t>(res.Unwrap());
        break;
    }
    case duct::core::PropertyType::Int32: {
        auto res = ReadU32(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::int32_t*>(propertyBuffer) = static_cast<std::int32_t>(res.Unwrap());
        break;
    }
    case duct::core::PropertyType::Int64: {
        auto res = ReadU64(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::int64_t*>(propertyBuffer) = static_cast<std::int64_t>(res.Unwrap());
        break;
    }
    case duct::core::PropertyType::Uint8: {
        auto res = ReadByte(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::uint8_t*>(propertyBuffer) = static_cast<std::uint8_t>(res.Unwrap());
        break;
    }
    case duct::core::PropertyType::Uint16: {
        auto res = ReadU16(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::uint16_t*>(propertyBuffer) = res.Unwrap();
        break;
    }
    case duct::core::PropertyType::Uint32: {
        auto res = ReadU32(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::uint32_t*>(propertyBuffer) = res.Unwrap();
        break;
    }
    case duct::core::PropertyType::Uint64: {
        auto res = ReadU64(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        *reinterpret_cast<std::uint64_t*>(propertyBuffer) = res.Unwrap();
        break;
    }
    case duct::core::PropertyType::Float32: {
        auto res = ReadU32(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        auto bits = res.Unwrap();
        std::memcpy(propertyBuffer, &bits, sizeof(float));
        break;
    }
    case duct::core::PropertyType::Float64: {
        auto res = ReadU64(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        auto bits = res.Unwrap();
        std::memcpy(propertyBuffer, &bits, sizeof(double));
        break;
    }
    case duct::core::PropertyType::String: {
        auto lenRes = ReadU32(offset);
        if (lenRes.IsErr())
            return AsVoidErr(lenRes);
        auto len = lenRes.Unwrap();
        if (offset + len > impl_->data.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "String length exceeds data boundary");
        }
        auto& str = *reinterpret_cast<std::string*>(propertyBuffer);
        str.assign(reinterpret_cast<const char*>(impl_->data.data() + offset), len);
        offset += len;
        break;
    }
    case duct::core::PropertyType::Float2:
    case duct::core::PropertyType::Float3:
    case duct::core::PropertyType::Float4: {
        int count = (prop.type == duct::core::PropertyType::Float2)   ? 2
                    : (prop.type == duct::core::PropertyType::Float3) ? 3
                                                                      : 4;
        auto byteCount = sizeof(float) * static_cast<std::size_t>(count);
        if (prop.size < byteCount) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Float vector property size is smaller than serialized width");
        }
        std::array<float, 4> f{};
        for (int i = 0; i < count; ++i) {
            auto res = ReadU32(offset);
            if (res.IsErr())
                return AsVoidErr(res);
            auto bits = res.Unwrap();
            std::memcpy(&f[i], &bits, sizeof(float));
        }
        std::memcpy(propertyBuffer, f.data(), byteCount);
        break;
    }
    case duct::core::PropertyType::Quat: {
        constexpr auto kQuatByteCount = sizeof(float) * 4;
        if (prop.size < kQuatByteCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Quat property size is smaller than serialized width");
        }
        std::array<float, 4> f{};
        for (int i = 0; i < 4; ++i) {
            auto res = ReadU32(offset);
            if (res.IsErr())
                return AsVoidErr(res);
            auto bits = res.Unwrap();
            std::memcpy(&f[i], &bits, sizeof(float));
        }
        std::memcpy(propertyBuffer, f.data(), kQuatByteCount);
        break;
    }
    case duct::core::PropertyType::EntityHandle: {
        auto res = ReadU64(offset);
        if (res.IsErr())
            return AsVoidErr(res);
        auto val = res.Unwrap();
        auto& h = *reinterpret_cast<duct::ecs::EntityHandle*>(propertyBuffer);
        h.index = static_cast<std::uint32_t>(val & 0xFFFFFFFF);
        h.generation = static_cast<std::uint32_t>((val >> 32) & 0xFFFFFFFF);
        break;
    }
    case duct::core::PropertyType::AssetId: {
        if (prop.size < sizeof(duct::core::AssetId)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "AssetId property size is smaller than serialized width");
        }
        duct::core::AssetId id;
        auto hiRes = ReadU64(offset);
        if (hiRes.IsErr())
            return AsVoidErr(hiRes);
        id.hi = hiRes.Unwrap();
        auto loRes = ReadU64(offset);
        if (loRes.IsErr())
            return AsVoidErr(loRes);
        id.lo = loRes.Unwrap();
        if (prop.access.kind == duct::core::PropertyAccessKind::Callback) {
            if (prop.access.setter == nullptr) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "AssetId property setter is not registered");
            }
            return prop.access.setter(buffer, &id);
        }
        std::memset(propertyBuffer, 0, prop.size);
        std::memcpy(propertyBuffer, &id, sizeof(id));
        break;
    }
    case duct::core::PropertyType::SceneEntityId: {
        if (prop.size < sizeof(duct::core::SceneEntityId)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "SceneEntityId property size is smaller than serialized width");
        }
        duct::core::SceneEntityId id;
        auto hiRes = ReadU64(offset);
        if (hiRes.IsErr())
            return AsVoidErr(hiRes);
        id.hi = hiRes.Unwrap();
        auto loRes = ReadU64(offset);
        if (loRes.IsErr())
            return AsVoidErr(loRes);
        id.lo = loRes.Unwrap();
        if (prop.access.kind == duct::core::PropertyAccessKind::Callback) {
            if (prop.access.setter == nullptr) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "SceneEntityId property setter is not registered");
            }
            return prop.access.setter(buffer, &id);
        }
        std::memset(propertyBuffer, 0, prop.size);
        std::memcpy(propertyBuffer, &id, sizeof(id));
        break;
    }
    default:
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported PropertyType in ReadPropertyValue");
    }
    return duct::Result<void>::Ok();
}

} // namespace duct::serial
