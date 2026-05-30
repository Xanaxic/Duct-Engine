#include "binary_writer.h"

#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>

namespace duct::serial {

namespace {
template <typename T> auto AsVoidErr(const duct::Result<T>& r) -> duct::Result<void> {
    return duct::Result<void>::Err(r.GetError(), std::string(r.GetMessage()));
}
} // namespace

class BinaryWriter::Impl {
  public:
    duct::core::TypeRegistry& registry;
    std::vector<std::byte> buffer;
    std::unordered_map<std::uint64_t, std::uint16_t> typeIndexMap;
    std::uint32_t objectCount = 0;
    std::optional<duct::ErrorInfo> lastError;

    explicit Impl(duct::core::TypeRegistry& r) : registry(r) {}
};

BinaryWriter::BinaryWriter(duct::core::TypeRegistry& registry)
    : impl_(std::make_unique<Impl>(registry)) {}

BinaryWriter::~BinaryWriter() = default;

void BinaryWriter::BeginDocument() {
    impl_->buffer.clear();
    impl_->typeIndexMap.clear();
    impl_->objectCount = 0;
    impl_->lastError.reset();
    impl_->buffer.resize(sizeof(BinaryHeader), std::byte{0});
}

void BinaryWriter::WriteU32(std::uint32_t value) {
    impl_->buffer.push_back(static_cast<std::byte>(value & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 16) & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 24) & 0xFF));
}

void BinaryWriter::WriteU64(std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        impl_->buffer.push_back(static_cast<std::byte>((value >> (i * 8)) & 0xFF));
    }
}

void BinaryWriter::WriteU16(std::uint16_t value) {
    impl_->buffer.push_back(static_cast<std::byte>(value & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
}

void BinaryWriter::WriteBytes(const void* data, std::size_t size) {
    auto* bytes = static_cast<const std::byte*>(data);
    impl_->buffer.insert(impl_->buffer.end(), bytes, bytes + size);
}

auto BinaryWriter::WriteObject(const void* object, std::uint64_t typeHash) -> duct::Result<void> {
    if (object == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "WriteObject: object must not be null");
    }

    auto typeResult = impl_->registry.GetComponentType(typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                       "WriteObject: typeHash not registered");
    }
    const auto& typeDesc = typeResult.Unwrap().get();

    auto tiResult = EnsureTypeRegistered(typeHash);
    if (tiResult.IsErr())
        return AsVoidErr(tiResult);
    auto typeIndex = tiResult.Unwrap();

    if (typeDesc.schemaVersion > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "WriteObject: schemaVersion exceeds u16 max");
    }

    auto payloadStart = impl_->buffer.size();
    WriteU16(typeIndex);
    WriteU16(static_cast<std::uint16_t>(typeDesc.schemaVersion));
    auto dataSizePos = impl_->buffer.size();
    WriteU32(0);

    auto dataStart = impl_->buffer.size();
    for (const auto& prop : typeDesc.properties) {
        if ((prop.hints & duct::core::PropertyHints::Transient) ==
            duct::core::PropertyHints::Transient) {
            continue;
        }
        auto* propPtr = static_cast<const std::byte*>(object) + prop.offset;
        auto propResult = WritePropertyValue(prop, propPtr);
        if (propResult.IsErr()) {
            impl_->buffer.resize(payloadStart);
            return propResult;
        }
    }

    auto dataEnd = impl_->buffer.size();
    auto dataSize = static_cast<std::uint32_t>(dataEnd - dataStart);

    impl_->buffer[dataSizePos] = static_cast<std::byte>(dataSize & 0xFF);
    impl_->buffer[dataSizePos + 1] = static_cast<std::byte>((dataSize >> 8) & 0xFF);
    impl_->buffer[dataSizePos + 2] = static_cast<std::byte>((dataSize >> 16) & 0xFF);
    impl_->buffer[dataSizePos + 3] = static_cast<std::byte>((dataSize >> 24) & 0xFF);

    ++impl_->objectCount;
    return duct::Result<void>::Ok();
}

auto BinaryWriter::EndDocument() -> std::vector<std::byte> {
    // Avoid potential alignment UB: impl_->buffer is std::vector<std::byte> (byte-aligned).
    BinaryHeader header{};
    header.magic = kBinaryMagic;
    header.version = kBinaryFormatVersion;
    header.flags = 0;
    std::memcpy(impl_->buffer.data(), &header, sizeof(header));

    auto typeTableStart = impl_->buffer.size();
    WriteU32(static_cast<std::uint32_t>(impl_->typeIndexMap.size()));

    std::vector<std::pair<std::uint64_t, std::string>> typeEntries(impl_->typeIndexMap.size());
    for (const auto& [hash, index] : impl_->typeIndexMap) {
        typeEntries[index] = {hash, impl_->registry.GetComponentType(hash).Unwrap().get().typeName};
    }

    for (const auto& [hash, name] : typeEntries) {
        WriteU64(hash);
        if (name.length() > std::numeric_limits<std::uint16_t>::max()) {
            impl_->lastError =
                duct::ErrorInfo{duct::ErrorCode::InvalidData, "Type name too long for u16"};
            return {};
        }
        WriteU16(static_cast<std::uint16_t>(name.length()));
        WriteBytes(name.data(), name.length());
    }
    auto typeTableEnd = impl_->buffer.size();
    auto typeTableSize = typeTableEnd - typeTableStart;

    // Copy type table to temp — can't insert from own iterators (UB on realloc)
    std::vector<std::byte> tempTypeTable(
        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableStart),
        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableEnd));
    impl_->buffer.erase(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableStart),
                        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableEnd));

    auto headerEnd = sizeof(BinaryHeader);
    impl_->buffer.insert(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(headerEnd),
                         tempTypeTable.begin(), tempTypeTable.end());

    auto dataSectionStart = headerEnd + typeTableSize;
    std::byte ocBytes[4];
    auto oc = impl_->objectCount;
    ocBytes[0] = static_cast<std::byte>(oc & 0xFF);
    ocBytes[1] = static_cast<std::byte>((oc >> 8) & 0xFF);
    ocBytes[2] = static_cast<std::byte>((oc >> 16) & 0xFF);
    ocBytes[3] = static_cast<std::byte>((oc >> 24) & 0xFF);
    impl_->buffer.insert(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(dataSectionStart),
                         ocBytes, ocBytes + 4);

    // CRC-32/ISO-HDLC over all bytes after the header (type table + object count + object data).
    // Stored as uint64 with high 32 bits zero to keep the 8-byte footer width unchanged.
    const auto crc = duct::core::Crc32(impl_->buffer.data() + headerEnd,
                                        impl_->buffer.size() - headerEnd);
    WriteU64(static_cast<std::uint64_t>(crc));

    return std::move(impl_->buffer);
}

auto BinaryWriter::GetLastError() const -> std::optional<duct::ErrorInfo> {
    return impl_->lastError;
}

auto BinaryWriter::WritePropertyValue(const duct::core::PropertyInfo& prop, const void* data)
    -> duct::Result<void> {
    switch (prop.type) {
    case duct::core::PropertyType::Bool:
        impl_->buffer.push_back(*static_cast<const bool*>(data) ? std::byte{1} : std::byte{0});
        break;
    case duct::core::PropertyType::Int8:
        impl_->buffer.push_back(static_cast<std::byte>(*static_cast<const std::int8_t*>(data)));
        break;
    case duct::core::PropertyType::Int16:
        WriteU16(static_cast<std::uint16_t>(*static_cast<const std::int16_t*>(data)));
        break;
    case duct::core::PropertyType::Int32:
        WriteU32(static_cast<std::uint32_t>(*static_cast<const std::int32_t*>(data)));
        break;
    case duct::core::PropertyType::Int64:
        WriteU64(static_cast<std::uint64_t>(*static_cast<const std::int64_t*>(data)));
        break;
    case duct::core::PropertyType::Uint8:
        impl_->buffer.push_back(*static_cast<const std::byte*>(data));
        break;
    case duct::core::PropertyType::Uint16:
        WriteU16(*static_cast<const std::uint16_t*>(data));
        break;
    case duct::core::PropertyType::Uint32:
        WriteU32(*static_cast<const std::uint32_t*>(data));
        break;
    case duct::core::PropertyType::Uint64:
        WriteU64(*static_cast<const std::uint64_t*>(data));
        break;
    case duct::core::PropertyType::Float32: {
        std::uint32_t bits;
        std::memcpy(&bits, data, sizeof(float));
        WriteU32(bits);
        break;
    }
    case duct::core::PropertyType::Float64: {
        std::uint64_t bits;
        std::memcpy(&bits, data, sizeof(double));
        WriteU64(bits);
        break;
    }
    case duct::core::PropertyType::String: {
        auto& str = *static_cast<const std::string*>(data);
        if (str.length() > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "String too long for u32 length");
        }
        WriteU32(static_cast<std::uint32_t>(str.length()));
        WriteBytes(str.data(), str.length());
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
        std::memcpy(f.data(), data, byteCount);
        for (int i = 0; i < count; ++i) {
            std::uint32_t bits;
            std::memcpy(&bits, &f[i], sizeof(float));
            WriteU32(bits);
        }
        break;
    }
    case duct::core::PropertyType::Quat: {
        constexpr auto kQuatByteCount = sizeof(float) * 4;
        if (prop.size < kQuatByteCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Quat property size is smaller than serialized width");
        }
        std::array<float, 4> f{};
        std::memcpy(f.data(), data, kQuatByteCount);
        for (int i = 0; i < 4; ++i) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &f[i], sizeof(float));
            WriteU32(bits);
        }
        break;
    }
    case duct::core::PropertyType::EntityHandle: {
        auto& h = *static_cast<const duct::ecs::EntityHandle*>(data);
        std::uint64_t val = (static_cast<std::uint64_t>(h.generation) << 32) | h.index;
        WriteU64(val);
        break;
    }
    case duct::core::PropertyType::AssetId: {
        if (prop.size < sizeof(duct::core::AssetId)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "AssetId property size is smaller than serialized width");
        }
        duct::core::AssetId id;
        std::memcpy(&id, data, sizeof(id));
        WriteU64(id.hi);
        WriteU64(id.lo);
        break;
    }
    default:
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported PropertyType in WritePropertyValue");
    }
    return duct::Result<void>::Ok();
}

auto BinaryWriter::EnsureTypeRegistered(std::uint64_t typeHash) -> duct::Result<std::uint16_t> {
    auto it = impl_->typeIndexMap.find(typeHash);
    if (it != impl_->typeIndexMap.end()) {
        return duct::Result<std::uint16_t>::Ok(it->second);
    }

    auto typeResult = impl_->registry.GetComponentType(typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                                "EnsureTypeRegistered: typeHash not found");
    }

    const auto& typeDesc = typeResult.Unwrap().get();
    if (typeDesc.typeName.length() > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Type name too long for u16 length prefix");
    }

    if (impl_->typeIndexMap.size() > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Too many component types for u16 type index");
    }

    auto index = static_cast<std::uint16_t>(impl_->typeIndexMap.size());
    impl_->typeIndexMap[typeHash] = index;
    return duct::Result<std::uint16_t>::Ok(index);
}

} // namespace duct::serial
